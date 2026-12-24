#include "Server.hpp"

#include <arpa/inet.h>   // htons() inet_ntop()
#include <fcntl.h>       // fcntl
#include <stdlib.h>      // strtol
#include <sys/socket.h>  // socket()
#include <sys/types.h>   // socket()
#include <sys/un.h>      // strerror()
#include <unistd.h>      // close

#include <cerrno>  // errno()
#include <iostream>

#include "Handlers.hpp"
#include "colors.hpp"

/*
TEST COMMAND FROM TERMINAL :
nc 127.0.0.1 55555 < file.txt
*/

#define MAX_INBUFFER_SIZE 510
#define SEPARATOR                                                              \
    "________________________________________________________________________" \
    "\n"
using std::cerr;
using std::cout;
using std::endl;
using std::string;

volatile sig_atomic_t g_serverRunning = true;

Server::Server(int port, const string& password)
    : _password(password), _listeningPort(port), _listeningSocketFD(-1) {}

Server::~Server() {}

bool Server::isPasswordAccepted(const string& password) const {
    return password == _password;
}

bool Server::openSocket() {
    if ((_listeningSocketFD = socket(AF_INET, SOCK_STREAM, 0)) == -1)
        cerr << CL_RED
             << "Issue w/ listening socket creation : " << strerror(errno)
             << " on listening socket fd : " << _listeningSocketFD << RESET
             << endl;

    // Only args allowed by subject
    if (fcntl(_listeningSocketFD, F_SETFL, O_NONBLOCK) == -1)
        cerr << CL_RED << "Issue w/ fcntl() : " << strerror(errno)
             << " on listening socket fd : " << _listeningSocketFD << RESET
             << endl;

    if (_listeningSocketFD == SYSCALL_ERROR) {
        cerr << CL_RED << "Socket failed - Error : " << strerror(errno) << RESET
             << endl;
        return false;
    }
    cout << "Listening FD is " << _listeningSocketFD << endl;
    return true;
}

bool Server::bindSocket() {
    memset(&_serverSocket, 0, sizeof(_serverSocket));

    _serverSocket.sin_family = AF_INET;
    // Network port - FYI htons() converts the unsigned short integer hostshort
    // from host byte order to the byte order used by network
    // Note for Lucas : htons (rather than htonl) must always be used for ports,
    // because ports are always 16 bits
    _serverSocket.sin_port = htons(_listeningPort);
    // IPv4 address - Here, every bit is 0 (INADDR_ANY is 0) - htonl() used
    // because IP is 32 bits
    // INADDR_ANY is a specific address that means that the server listens to
    // all the local IPv4 compatible with this socket
    _serverSocket.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(_listeningSocketFD, reinterpret_cast<sockaddr*>(&_serverSocket),
             sizeof(_serverSocket)) != 0) {
        cerr << CL_RED << "Binding failed - Error : " << strerror(errno)
             << RESET << endl;
        close(_listeningSocketFD);
        return false;
    }
    cout << "Binding Success !\n";
    return true;
}

bool Server::listenSetUp() {
    // 4 = Size of queue for incoming connexions (not accepted yet)
    if (listen(_listeningSocketFD, 4) != 0) {
        cerr << CL_RED << "Listening failed - Error : " << strerror(errno)
             << RESET << endl;
        close(_listeningSocketFD);
        return false;
    }
    cout << "Listening ...\n";
    return true;
}

void Server::pollAndAccept() {
    setUpNewSocket(_listeningSocketFD);

    while (g_serverRunning) {
        updatePollEvents();
        if (poll(&_pollfdParty[0], static_cast<nfds_t>(_pollfdParty.size()),
                 1000) == SYSCALL_ERROR) {
            cerr
                << CL_BLUE_REVERT
                << "\nThanks for shopping at IRC, see you next time, tschüssi !"
                << RESET << endl;
            break;
        } else {
            if (_pollfdParty[0].revents & POLLIN) acceptNewClient();
        }
        processPollEvents();
    }
    closeBeforeExit();
}

void Server::updatePollEvents() {
    std::map<int, Client>::iterator currentClientInstance;
    for (std::vector<pollfd>::iterator it = _pollfdParty.begin();
         it != _pollfdParty.end(); it++) {
        if ((*it).fd == _listeningSocketFD) continue;
        currentClientInstance = findCurrentClientInstance((*it).fd);
        if (currentClientInstance != _clientsParty.end()) {
            (*it).events = POLLIN;
            if ((*currentClientInstance).second.hasOutput())
                (*it).events |= POLLOUT;
        }
    }
}

void Server::acceptNewClient() {
    sockaddr_in newClientAddr;
    memset(&newClientAddr, 0, sizeof(sockaddr_in));
    socklen_t addrlen = sizeof(newClientAddr);
    int clientSocket =
        accept(_pollfdParty[0].fd, (struct sockaddr*)&newClientAddr, &addrlen);
    if (clientSocket == -1) {
        cerr << CL_RED << "Fail to accept Client socket\n" << RESET;
        return;
    }

    string convIP = convClientIP(newClientAddr.sin_addr);
    if (convIP.empty()) {
        close(clientSocket);
        return;
    }

    cout << CL_LIGHT_BLUE
         << "Client port is : " << ntohs(newClientAddr.sin_port)
         << "\nClient IP is : " << convIP << RESET << endl;
    // Only args allowed by subject
    if (fcntl(clientSocket, F_SETFL, O_NONBLOCK) == -1) {
        cerr << CL_RED
             << "fcntl failed on setting Client socket to non blocking : "
             << strerror(errno) << " (fd : " << clientSocket << ")" RESET
             << endl;
        close(clientSocket);
    } else {
        // Add last clientSocket in _pollfdParty + _clientsParty :
        setUpNewSocket(clientSocket);
        Client newClient(clientSocket);
        newClient.setHostname(convIP);
        _clientsParty.insert(std::pair<int, Client>(clientSocket, newClient));
    }
}

string Server::convClientIP(const in_addr rawClientIP) {
    // man inet_ntop() : The buffer must be at least
    // INET_ADDRSTRLEN bytes long
    char buffer[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &rawClientIP, buffer, INET_ADDRSTRLEN)) {
        cerr << CL_RED
             << "Fail in IP to string conversion : " << strerror(errno) << RESET
             << endl;
        return "";
    }
    string convIP(buffer);
    return convIP;
}

void Server::processPollEvents() {
    std::map<int, Client>::iterator currentClientInstance;

    for (std::vector<pollfd>::iterator it = _pollfdParty.begin();
         it != _pollfdParty.end(); it++) {
        // Find current instance to check its hasOutput() return
        if ((currentClientInstance = findCurrentClientInstance((*it).fd)) ==
            _clientsParty.end())
            continue;
        // To check if Client removed at the end of the loop
        size_t vecSize = _pollfdParty.size();
        if ((*it).fd == _listeningSocketFD) continue;
        // POLLIN = There is data to read
        if ((*it).revents & POLLIN) {
            it = receiveAndSendToParsing((*it).fd, it);
            if (vecSize != _pollfdParty.size()) it--;
            continue;
        }
        // POLLERR = Error condition
        // POLLHUP = Hung up (Full list in poll.h)
        else if (((*it).revents & POLLERR) || ((*it).revents & POLLHUP)) {
            cout << CL_RED_REVERT << "Debug - revents is not POLLIN : ["
                 << "]\n"
                 << RESET;
            it = removeClient((*it).fd);
            it--;
            continue;
        }
        // POLLOUT = There is data to write from the outBuffer
        if ((*it).revents & POLLOUT) {
            sendOutBuffer((*it).fd, currentClientInstance);
        }
        if (vecSize != _pollfdParty.size()) it--;
    }
}

//  Send the _outBuffer to the socket of the client
//  and remove the bytes that were already sent.
void Server::sendOutBuffer(
    int clientSocket, std::map<int, Client>::iterator currentClientInstance) {
    const std::string& outBuff = (*currentClientInstance).second.getOutBuffer();
    int sizeToSend = outBuff.size();

    ssize_t bytesSent = send(clientSocket, outBuff.c_str(), sizeToSend, 0);
    if (bytesSent == -1) {
        cerr << CL_RED
             << "Issue while sending outBuffer to Client : " << strerror(errno)
             << RESET << endl;
    } else if (bytesSent != sizeToSend) {
        cerr << CL_RED << "Bytes missing while sending outBuffer to Client"
             << RESET << endl;
        (*currentClientInstance)
            .second.eraseOutBuffer(bytesSent);  // Erase the incomplete string
    } else {
        // Success
        (*currentClientInstance).second.eraseOutBuffer(bytesSent);
    }
}

std::vector<pollfd>::iterator Server::receiveAndSendToParsing(
    int clientSocket, std::vector<pollfd>::iterator currentPos) {
    cout << CL_BRIGHT_PURPLE_BOLD << SEPARATOR
         << "\t\t\t*** BYTES INCOMING ! ***\n"
         << RESET;

    ssize_t bytesReceived = 0;
    // Change size to INT_MAX ? More ? Less ? Change also for recv
    char buffer[10000] = {0};
    // arg 3 must be buffer size
    bytesReceived = recv(clientSocket, &buffer, 10000, 0);

    if (bytesReceived == -1)
    // Subject : After recv(),you must not rely on errno to decide what to
    // do next (for instance, reading again after errno == EAGAIN). Doing so
    // will set your grade to 0.
    {
        cerr << CL_BLUE
             << "recv() returned -1 : Nothing to read or issue ? "
                "Investigate. "
                "Tmp Debug Errno (forbidden - to remove) : "
             << strerror(errno) << RESET << endl;
        return currentPos;
    } else if (bytesReceived == 0) {
        cout << CL_YELLOW << "Bye Bye fd " << clientSocket << " !\n"
             << RESET << endl;
        return (removeClient(clientSocket));
    }

    // Client not found (edge case, low probability) :
    std::map<int, Client>::iterator currentClientInstance;
    if ((currentClientInstance = findCurrentClientInstance(clientSocket)) ==
        _clientsParty.end())
        return currentPos;

    string& clientInBuffer = (*currentClientInstance).second.getInBuffer();
    // Put the bits received in client inBuffer
    clientInBuffer.append(buffer, bytesReceived);

    cout << bytesReceived << " bytes received"
         << " from FD " << clientSocket << "\n\n"
         << RESET;

    if (clientInBuffer.find('\n' /*, sizeof(clientInBuffer)*/) ==
        clientInBuffer.npos) {
        cout << CL_PURPLE_DIM
             << "Command cropped (additional bytes incoming ...)\n"
             << RESET;
    } else {
        cout << CL_BLUE_DIM
             << "\tLine return found - Checking if string good to go to "
                "parsing ...\n"
             << RESET;
        sendString(currentClientInstance, clientInBuffer);
    }

    return currentPos;
}

std::map<int, Client>::iterator Server::findCurrentClientInstance(
    int clientSocket) {
    std::map<int, Client>::iterator currentClientInstance =
        _clientsParty.find(clientSocket);
    if (currentClientInstance == _clientsParty.end())
        return _clientsParty.end();
    return currentClientInstance;
}

void Server::sendString(std::map<int, Client>::iterator currentClientInstance,
                        string& clientInBuffer) {
    while (clientInBuffer.find_first_of('\n') != string::npos) {
        // save iterator/position for \n
        size_t lineFeedIndex = clientInBuffer.find_first_of('\n');
        // '\n' will be removed here - Tmp has what we want to send
        string tmp = clientInBuffer.substr(0, lineFeedIndex);
        if (tmp.find('\r') != string::npos) {
            tmp.erase(lineFeedIndex - 1);
        }
        if (tmp.size() > 510) {
            cerr << CL_RED_BOLD << "Line too long\n" << RESET;
        } else {
            cout << CL_GREEN_BOLD
                 << "\t... GOOD TO GO ! - Full line to be handled : [" << tmp
                 << "]\n"
                 << RESET;
            // Handle to parsing
            handleLine(*this, (*currentClientInstance).second, tmp);
            // Clear client inBuffer for the next command
            tmp.clear();
            std::cout << "\n" CL_GREEN_DIM << "Client outBuffer : ["
                      << (*currentClientInstance).second.getOutBuffer() << "]\n"
                      << RESET;
        }
        // Clear temp for the next command
        tmp.clear();
        // Crop the buffer to keep what hasn't been sent yet
        clientInBuffer.erase(0, lineFeedIndex + 1);
    }
}

// _listeningSocket is at position [0] or (_pollfdParty.begin())
void Server::setUpNewSocket(int socketFDToAdd) {
    pollfd NewSocket;
    memset(&NewSocket, 0, sizeof(NewSocket));
    // FD I want to monitor
    NewSocket.fd = socketFDToAdd;
    // = What is expected from this pollfd
    // Check full list in man poll() or poll.h
    // If many needed, separate with a pipe sign
    // POLLOUT not added here because it shouldn't be on the whole time
    NewSocket.events = POLLIN;

    _pollfdParty.push_back(NewSocket);
}

std::vector<pollfd>::iterator Server::removeClient(int clientSocket) {
    // Functions by Jony
    ServerState& current = getState();
    current.removeClientFromAllChannels(clientSocket);

    std::vector<pollfd>::iterator nextClientSocket;
    nextClientSocket = _pollfdParty.end();
    // From struct _clientsParty
    _clientsParty.erase(clientSocket);
    // From struct _pollfdParty
    for (std::vector<pollfd>::iterator it = _pollfdParty.begin();
         it != _pollfdParty.end(); it++) {
        if ((*it).fd == clientSocket) {
            nextClientSocket = _pollfdParty.erase(it);
            break;
        }
    }
    close(clientSocket);
    return nextClientSocket;
}

// Close all opened sockets & FDs
void Server::closeBeforeExit() {
    if (_pollfdParty.empty()) return;

    for (std::vector<pollfd>::iterator it = (_pollfdParty.begin());
         it != _pollfdParty.end(); it++) {
        close((*it).fd);
    }
    _pollfdParty.clear();
}

// Serverstate functions
ServerState& Server::getState() { return _state; }

void Server::queueMessage(int fd, const std::string& msg) {
    std::map<int, Client>::iterator it = _clientsParty.find(fd);
    if (it != _clientsParty.end()) {
        it->second.queue(msg);
    }
}

// return client nickname
int Server::findFdByNickname(const std::string& nickname) {
    for (std::map<int, Client>::iterator it = _clientsParty.begin();
         it != _clientsParty.end(); ++it) {
        if (it->second.getNickname() == nickname) {
            return it->first;
        }
    }
    return -1;
}

std::string Server::findNicknameByFd(int fd) {
    std::map<int, Client>::iterator it = _clientsParty.find(fd);
    if (it == _clientsParty.end()) return "";
    return it->second.getNickname();
}
