#include "Handlers.hpp"

#include <cctype>
#include <cstddef>
#include <set>
#include <string>

#include "Client.hpp"
#include "IrcMacros.hpp"
#include "Message.hpp"
#include "Parser.hpp"
#include "Replies.hpp"
#include "Server.hpp"
#include "Utils.hpp"

// sends the welcome block (001-004 and 422)
// once the client finished the registration (password + nickname + username)
// USER, NICK and PASS can arrive in any order, so each of them
// calls welcomeIfRegistered() and the last one triggers the welcome block
static void welcomeIfRegistered(Client& client) {
    if (!client.isRegistered() || client.isWelcomeOk()) return;
    client.setWelcomeOk();  // flag for not sending the welcome twice
    client.queue(
        numericReply(client, RPL_WELCOME, RPL_WELCOME_MSG + client.prefix()));
    client.queue(numericReply(client, RPL_YOURHOST, RPL_YOURHOST_MSG));
    client.queue(numericReply(client, RPL_CREATED, RPL_CREATED_MSG));
    client.queue(numericReply(client, RPL_MYINFO, RPL_MYINFO_MSG));
    client.queue(numericReply(client, ERR_NOMOTD, ERR_NOMOTD_MSG));
}

// a function pointer (calling through a lookup table)
typedef void (*Handler)(Server&, Client&, const Message&);

// a row in the lookup table (command name, handler function)
// ex: {"JOIN", handleJoin}
struct Command {
    const char* name;
    Handler handler;
};

// when the client enters a channel
//     - client gets the topic
//     - client gets the names list
// Ex: anna (operator) and pedro are in #42berlin and johnny joins, johnny
// receives:
// :oipoulette 331 johnny #42berlin :No topic is set
// :oipoulette 353 johnny = #42berlin :@anna pedro johnny
// :oipoulette 366 johnny #42berlin :End of /NAMES list
static void sendChannelInfo(Server& server, Client& client, Channel& channel) {
    const std::string name = channel.getName();
    if (channel.getTopic().empty()) {
        client.queue(
            numericReply(client, RPL_NOTOPIC, name + " " RPL_NOTOPIC_MSG));
    } else {
        client.queue(
            numericReply(client, RPL_TOPIC, name + " :" + channel.getTopic()));
    }
    std::string names;
    const std::set<int>& members = channel.getMembers();
    for (std::set<int>::const_iterator it = members.begin();
         it != members.end(); ++it) {
        if (!names.empty()) names += " ";  // all names separated by space
        if (channel.isOperator(*it)) names += "@";
        names += server.findNicknameByFd(*it);
    }
    client.queue(
        numericReply(client, RPL_NAMREPLY, "= " + name + " :" + names));
    client.queue(
        numericReply(client, RPL_ENDOFNAMES, name + " " RPL_ENDOFNAMES_MSG));
}

// Channel name should start with '#'
static bool isValidChannelName(const std::string& name) {
    // channel cannot be only '#'
    if (name.size() < 2 || name.size() > MAX_CHANNEL_LENGTH) return false;
    if (name[0] != '#') return false;
    for (std::size_t i = 0; i < name.size(); i++) {
        unsigned char c = static_cast<unsigned char>(name[i]);
        // c <= ' ' for space and invisible chars (CR, etc)
        // Ascii 127 = DEL
        // ',' separates channels: "JOIN #berlin,#sk8" would enter both
        // channels, but a list is not supported in the current version
        if (c <= ' ' || c == 127 || c == ',') return false;
    }
    return true;
}

// message should be: JOIN <#channel>
static void handleJoin(Server& server, Client& client, const Message& message) {
    if (message.params.empty()) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS,
                                  "JOIN " ERR_NEEDMOREPARAMS_MSG));
        return;
    }
    std::string channelName = message.params[0];

    if (!isValidChannelName(channelName)) {
        client.queue(numericReply(client, ERR_NOSUCHCHANNEL,
                                  channelName + " " + ERR_NOSUCHCHANNEL_MSG));
        return;
    }
    // already in the channel: nothing to do
    Channel* channel = server.getState().getChannel(channelName);
    if (channel && channel->isMember(client.getFd())) return;

    // find or create the channel and add the client
    server.getState().handleJoin(client.getFd(), channelName);
    channel = server.getState().getChannel(channelName);

    // tell all members that the client entered the channel
    std::string joinMsg = ":" + client.prefix() + " JOIN " + channelName;
    std::vector<int> targets =
        channel->getBroadcastTargets(BROADCAST_EXCLUDE_NOBODY);
    for (size_t i = 0; i < targets.size(); i++) {
        server.queueMessage(targets[i], joinMsg);
    }
    sendChannelInfo(server, client, *channel);
}

static bool isValidNickname(const std::string& nickname) {
    if (nickname.empty() || nickname.size() > MAX_NICK_LENGTH) return false;
    const std::string specialChar = "[]\\`_^{|}";
    for (std::size_t i = 0; i < nickname.size(); i++) {
        unsigned char c = static_cast<unsigned char>(nickname[i]);
        if (std::isalpha(c) ||
            specialChar.find(nickname[i]) != std::string::npos)
            continue;
        if (i > 0 && (std::isdigit(c) || c == '-')) continue;
        return false;
    }
    return true;
}

// message should be: NICK <nickname>
// replies: 431 (no nickname), 432 (bad nickname), 433 (already in use)
static void handleNick(Server& server, Client& client, const Message& message) {
    if (message.params.empty()) {
        client.queue(
            numericReply(client, ERR_NONICKNAMEGIVEN, ERR_NONICKNAMEGIVEN_MSG));
        return;
    }
    const std::string nick = message.params[0];
    if (!isValidNickname(nick)) {
        client.queue(numericReply(client, ERR_ERRONEUSNICKNAME,
                                  nick + " " ERR_ERRONEUSNICKNAME_MSG));
        return;
    }
    const int foundFd = server.findFdByNickname(nick);
    if (foundFd != -1 && foundFd != client.getFd()) {
        client.queue(numericReply(client, ERR_NICKNAMEINUSE,
                                  nick + " " ERR_NICKNAMEINUSE_MSG));
        return;
    }
    client.setNickname(nick);
    welcomeIfRegistered(client);
}

// message should be: PING <token>
static void handlePing(Server&, Client& client, const Message& message) {
    if (message.params.empty()) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS,
                                  "PING " ERR_NEEDMOREPARAMS_MSG));
        return;
    }
    client.queue(pongReply(message.params[0]));
}

// message should be: PASS <password>
// replies: 461 (no password give), 462 (already registered),
//         464 (wrong password), nothing if the password is right
static void handlePass(Server& server, Client& client, const Message& message) {
    if (message.params.empty()) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS,
                                  "PASS " ERR_NEEDMOREPARAMS_MSG));
        return;
    }
    // the password cannot be sent again after the registration
    if (client.isRegistered()) {
        client.queue(numericReply(client, ERR_ALREADYREGISTRED,
                                  ERR_ALREADYREGISTRED_MSG));
        return;
    }
    // wrong password: 464 and the client stays without password
    if (!server.isPasswordAccepted(message.params[0])) {
        client.queue(
            numericReply(client, ERR_PASSWDMISMATCH, ERR_PASSWDMISMATCH_MSG));
        // TODO: close the connection after ERR_PASSWDMISMATCH (issue #26)
        return;
    }
    // right password: no reply
    client.setPasswordOk();
    welcomeIfRegistered(client);
}

// message should be: USER <username> <mode> <unused> :<realname>
// EX: USER ssin 0 * :Sara Sin
static void handleUser(Server&, Client& client, const Message& message) {
    if (message.params.size() < 4) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS,
                                  "USER " ERR_NEEDMOREPARAMS_MSG));
        return;
    }
    if (client.isRegistered()) {
        client.queue(numericReply(client, ERR_ALREADYREGISTRED,
                                  ERR_ALREADYREGISTRED_MSG));
        return;
    }
    client.setUsername(message.params[0]);
    welcomeIfRegistered(client);
}

// message should be: PRIVMSG <target> :<message>
static void handlePrivmsg(Server& server, Client& client,
                          const Message& message) {
    if (message.params.size() < 2) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS,
                                  "PRIVMSG " ERR_NEEDMOREPARAMS_MSG));
        return;
    }

    std::string target = message.params[0];
    std::string msg = message.params[1];

    // send message to the channel
    if (!target.empty() && target[0] == '#') {
        std::vector<int> targets =
            server.getState().handlePrivmsg(client.getFd(), target);
        std::string fullMsg =
            ":" + client.prefix() + " PRIVMSG " + target + " :" + msg;
        for (size_t i = 0; i < targets.size(); ++i) {
            server.queueMessage(targets[i], fullMsg);
        }
    } else {
        // personal message by nickname
        int targetFd = server.findFdByNickname(target);
        if (targetFd == -1) {
            client.queue(numericReply(client, ERR_NOSUCHNICK,
                                      target + " " ERR_NOSUCHNICK_MSG));
        } else {
            std::string fullMsg =
                ":" + client.prefix() + " PRIVMSG " + target + " :" + msg;
            server.queueMessage(targetFd, fullMsg);
        }
    }
}

// message should be: PART <#channel>
static void handlePart(Server& server, Client& client, const Message& message) {
    if (message.params.empty()) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS,
                                  "PART " ERR_NEEDMOREPARAMS_MSG));
        return;
    }

    std::string channelName = message.params[0];
    Channel* channel = server.getState().getChannel(channelName);
    if (!channel || !channel->isMember(client.getFd())) {
        return;  // if there is no channel or client is not member of this
                 // channel
    }
    std::string partMsg = ":" + client.prefix() + " PART " + channelName;
    // send message all of the members of channel
    std::vector<int> targets =
        channel->getBroadcastTargets(BROADCAST_EXCLUDE_NOBODY);
    for (size_t i = 0; i < targets.size(); ++i) {
        server.queueMessage(targets[i], partMsg);
    }
    // remove from domain
    server.getState().handlePart(client.getFd(), channelName);
}

// message should be: KICK <#channel> <nickname> [reason]
static void handleKick(Server& server, Client& client, const Message& message) {
    if (message.params.size() < 2) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS,
                                  "KICK " ERR_NEEDMOREPARAMS_MSG));
        return;
    }

    std::string channelName = message.params[0];
    std::string targetNick = message.params[1];
    std::string reason =
        (message.params.size() > 2) ? message.params[2] : "Kicked";

    Channel* channel = server.getState().getChannel(channelName);
    if (!channel) {
        client.queue(numericReply(client, ERR_NOSUCHCHANNEL,
                                  channelName + " " + ERR_NOSUCHCHANNEL_MSG));
        return;
    }
    // isOperotor
    if (!channel->isOperator(client.getFd())) {
        client.queue(
            numericReply(client, ERR_CHANOPRIVSNEEDED,
                         channelName + " " + ERR_CHANOPRIVSNEEDED_MSG));
        return;
    }
    // find kicked clients fd
    int targetFd = server.findFdByNickname(targetNick);
    if (targetFd == -1 || !channel->isMember(targetFd)) {
        client.queue(numericReply(client, ERR_NOSUCHNICK,
                                  targetNick + " " + ERR_NOSUCHNICK_MSG));
        return;
    }
    // formatting the msg
    std::string kickMsg = ":" + client.prefix() + " KICK " + channelName + " " +
                          targetNick + " :" + reason;
    std::vector<int> targets =
        channel->getBroadcastTargets(BROADCAST_EXCLUDE_NOBODY);
    for (size_t i = 0; i < targets.size(); ++i) {
        server.queueMessage(targets[i], kickMsg);
    }
    // remove from domain
    server.getState().handlePart(targetFd, channelName);
}

static bool isAllowedBeforeRegistration(const std::string& command) {
    return command == "PASS" || command == "NICK" || command == "USER" ||
           command == "QUIT";
}

struct ModeContext {
    Server& server;
    Client& client;
    Channel* channel;
    std::string channelName;
    bool adding;
    std::string param;
};

static bool modeInvite(const ModeContext& ctx) {
    ctx.channel->setInviteOnly(ctx.adding);
    return true;
}

static bool modeTopic(const ModeContext& ctx) {
    ctx.channel->setTopicRestricted(ctx.adding);
    return true;
}

static bool modeKey(const ModeContext& ctx) {
    if (ctx.adding && !ctx.param.empty()) {
        ctx.channel->setKey(ctx.param);
        return true;
    } else if (!ctx.adding) {
        ctx.channel->setKey("");
        return true;
    }
    return false;
}

static bool modeLimit(const ModeContext& ctx) {
    if (!ctx.adding) {
        ctx.channel->setLimit(0);
        return true;
    }
    int limit;
    if (!safeAtoi(ctx.param.c_str(), limit) || limit <= 0)
        return false;
    ctx.channel->setLimit(limit);
    return true;
}

static bool modeOperator(const ModeContext& ctx) {
    int targetFd = ctx.server.findFdByNickname(ctx.param);
    if (targetFd != -1 && ctx.channel->isMember(targetFd)) {
        if (ctx.adding) {
            ctx.channel->addOperator(targetFd);
        } else {
            ctx.channel->removeOperator(targetFd);
        }
        return true;
    } else {
        ctx.client.queue(numericReply(ctx.client, ERR_NOSUCHNICK, ctx.param + " " ERR_NOSUCHNICK_MSG));
    }
    return false;
}

typedef bool (*ModeHandler)(const ModeContext&);

struct ModeCommand {
    char mode;
    bool needsParam;
    ModeHandler handler;
};

static const ModeCommand modeCommand[] = {
    {'i', false, modeInvite},
    {'t', false, modeTopic},
    {'k', true, modeKey},
    {'l', true, modeLimit},
    {'o', true, modeOperator},
};

// find the right command from the lookup table
static const ModeCommand* findModeCommand(char c) {
    const std::size_t n = sizeof(modeCommand) / sizeof(modeCommand[0]);
    for (std::size_t i = 0; i < n; ++i) {
        if (modeCommand[i].mode == c) return &modeCommand[i];
    }
    return NULL;
}

// let other members know about the changes
static void broadcastMode(Server &server, const ModeContext& ctx, char mode) {
    std::string msg = ":" + ctx.client.prefix() + " MODE " + ctx.channelName + " " + (ctx.adding ? + "+" : "-") + mode;
    if (!ctx.param.empty()) msg += " " + ctx.param;

    std::vector<int> targets = ctx.channel->getBroadcastTargets(BROADCAST_EXCLUDE_NOBODY);
    for (size_t i = 0; i < targets.size(); ++i) {
        server.queueMessage(targets[i], msg);
    }
}

// MODE <#channel> <modeStr> [params...]
static void handleMode(Server& server, Client& client, const Message& message) {
    if (message.params.empty()) {
        client.queue(numericReply(client, ERR_NEEDMOREPARAMS, "MODE " ERR_NEEDMOREPARAMS_MSG));
        return;
    }

    std::string target = message.params[0];

    // channel modes
    if (target.empty() || target[0] != '#') {
        return;
    }

    Channel* channel = server.getState().getChannel(target);
        if (!channel->isOperator(client.getFd())) {
        client.queue(numericReply(client, ERR_CHANOPRIVSNEEDED,
                                  target + " " ERR_CHANOPRIVSNEEDED_MSG));
        return;
    }

    if (message.params.size() == 1) {
        std::string modes = "+";
        if (channel->isInviteOnly()) modes += "i";
        if (channel->isTopicRestricted()) modes += "t";
        if (!channel->getKey().empty()) modes += "k";
        if (channel->getLimit() > 0) modes += "l";
        client.queue(numericReply(client, RPL_CHANNELMODEIS,
                                    target + " " + modes));
        return;
    }

    std::string modeStr = message.params[1];
    bool adding = true; // if '+' true, - false
    std::size_t paramIdx = 2; // from param 2, mode parameters

    // parsing the mode string
    for (std::size_t i = 0; i < modeStr.size(); ++i) {
        char c = modeStr[i];
        if (c == '+') { adding = true; continue; }
        if (c == '-') { adding = false; continue; }

        // lookup from table
        const ModeCommand* cmd = findModeCommand(c);
        if (!cmd) {
            client.queue(numericReply(client, ERR_UNKNOWNMODE, std::string(1, c) + " " ERR_UNKNOWNMODE_MSG));
            continue;
        }

        // if mode needs param, we will get from params
        std::string param;
        if (cmd->needsParam) {
            if (paramIdx >= message.params.size()) {
                client.queue(numericReply(client, ERR_NEEDMOREPARAMS, "MODE " ERR_NEEDMOREPARAMS_MSG));
                return;
            }
            param = message.params[paramIdx++];
        }

        ModeContext ctx = {server,client, channel, target, adding, param};
        if (cmd->handler(ctx)) {
            // let others know about changes
            broadcastMode(server, ctx, c); 
        }
    }
}

// lookup table
static const Command commands[] = {
    {"JOIN", handleJoin}, {"NICK", handleNick}, {"PING", handlePing},
    {"PASS", handlePass}, {"USER", handleUser}, {"PRIVMSG", handlePrivmsg},
    {"PART", handlePart}, {"KICK", handleKick}, {"MODE", handleMode},
};

// finds the right command in the lookup table and calls its handler
void handleLine(Server& server, Client& client, const std::string& line) {
    Message message = parseLine(line);
    if (message.command.empty()) return;

    // search the handler in the lookup table
    const std::size_t numberOfRows = sizeof(commands) / sizeof(commands[0]);
    for (std::size_t i = 0; i < numberOfRows; i++) {
        if (message.command == commands[i].name) {
            if (!client.isRegistered() &&
                !isAllowedBeforeRegistration(message.command)) {
                client.queue(numericReply(client, ERR_NOTREGISTERED,
                                          ERR_NOTREGISTERED_MSG));
                return;
            }
            commands[i].handler(server, client, message);
            return;
        }
    }
    // command is not in the lookup table
    client.queue(numericReply(client, ERR_UNKNOWNCOMMAND,
                              message.command + " " ERR_UNKNOWNCOMMAND_MSG));
}
