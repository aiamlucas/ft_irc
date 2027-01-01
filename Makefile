CXX       = c++
CXXFLAGS  = -Wall -Wextra -Werror -std=c++98
CPPFLAGS  = -Iincludes
NAME      = ircserv

ifeq ($(DEBUG),1)
CXXFLAGS += -g -O0
endif

SRC     =  src/main.cpp
SRC     += src/Utils.cpp
SRC     += src/engine/Server.cpp
SRC     += src/engine/Client.cpp
SRC     += src/domain/Channel.cpp
SRC		+= src/domain/ServerState.cpp
SRC     += src/protocol/Parser.cpp
SRC     += src/protocol/Replies.cpp
SRC     += src/protocol/Handlers.cpp

OBJ     =  $(SRC:.cpp=.o)

TEST_NAME =  test_protocol
TEST_SRC  =  tests/test_parser.cpp
TEST_SRC  += src/protocol/Parser.cpp
TEST_CHANNEL_NAME =  test_channel
TEST_CHANNEL_SRC     =  tests/test_channel.cpp
TEST_CHANNEL_SRC     += src/domain/Channel.cpp
TEST_CHANNEL_OBJ     =  $(TEST_CHANNEL_SRC:.cpp=.o)

TEST_DOMAIN_NAME =  test_domain
TEST_DOMAIN_SRC  =  tests/test_domain.cpp
TEST_DOMAIN_SRC  += src/domain/ServerState.cpp
TEST_DOMAIN_SRC  += src/domain/Channel.cpp
TEST_DOMAIN_OBJ  =  $(TEST_DOMAIN_SRC:.cpp=.o)

TEST_OBJ  =  $(TEST_SRC:.cpp=.o)

TEST_HANDLERS_NAME =  test_handlers
TEST_HANDLERS_SRC  =  tests/test_handlers.cpp
TEST_HANDLERS_SRC  += src/protocol/Handlers.cpp
TEST_HANDLERS_SRC  += src/protocol/Parser.cpp
TEST_HANDLERS_SRC  += src/protocol/Replies.cpp
TEST_HANDLERS_SRC  += src/engine/Client.cpp
TEST_HANDLERS_SRC  += src/engine/Server.cpp
TEST_HANDLERS_SRC  += src/domain/ServerState.cpp
TEST_HANDLERS_SRC  += src/domain/Channel.cpp
TEST_HANDLERS_SRC  += src/Utils.cpp

TEST_HANDLERS_OBJ  =  $(TEST_HANDLERS_SRC:.cpp=.o)

all: $(NAME)

$(NAME): $(OBJ)
	$(CXX) $(CXXFLAGS) $(OBJ) -o $(NAME)
	@echo "$(NAME) compiled"

test: test-protocol test-handlers test-channel test-domain

test-protocol: $(TEST_OBJ)
	$(CXX) $(CXXFLAGS) $(TEST_OBJ) -o $(TEST_NAME)
	./$(TEST_NAME)

test-handlers: $(TEST_HANDLERS_OBJ)
	$(CXX) $(CXXFLAGS) $(TEST_HANDLERS_OBJ) -o $(TEST_HANDLERS_NAME)
	./$(TEST_HANDLERS_NAME)

test-channel: $(TEST_CHANNEL_OBJ)
	$(CXX) $(CXXFLAGS) $(TEST_CHANNEL_OBJ) -o $(TEST_CHANNEL_NAME)
	./$(TEST_CHANNEL_NAME)

test-domain: $(TEST_DOMAIN_OBJ)
	$(CXX) $(CXXFLAGS) $(TEST_DOMAIN_OBJ) -o $(TEST_DOMAIN_NAME)
	./$(TEST_DOMAIN_NAME)

%.o: %.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJ) $(TEST_OBJ) $(TEST_HANDLERS_OBJ) $(TEST_CHANNEL_OBJ) $(TEST_DOMAIN_OBJ)

fclean: clean
	rm -f $(NAME) $(TEST_NAME) $(TEST_HANDLERS_NAME) $(TEST_CHANNEL_NAME) $(TEST_DOMAIN_NAME)

re: fclean all

.PHONY: all clean fclean re test test-protocol test-handlers test-channel test-domain
