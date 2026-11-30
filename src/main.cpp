#include <stdlib.h>  // EXIT_FAILURE & EXIT_SUCCESS

#include <csignal>  //SIGINT

#include "Server.hpp"
#include "Utils.hpp"
#include "string.h"  // memset

using std::cerr;
using std::endl;

volatile sig_atomic_t g_ServerRunning = true;

void sigHandler(int sigNumber);

int main(int argc, char* argv[]) {
    if (argc != 3) {
        cerr << "Usage: " << argv[0] << " <port> <password>" << endl;
        return EXIT_FAILURE;
    }
    if (argsCheck(argv) == INVALID_ARGS) return EXIT_FAILURE;

    Server OiPoulette(static_cast<int>(strtol(argv[1], NULL, 10)), argv[2]);

    struct sigaction sigAc;
    memset(&sigAc, 0, sizeof(sigAc));
    sigemptyset(&sigAc.sa_mask);
    sigAc.sa_handler = &sigHandler;
    sigaction(SIGINT, &sigAc, NULL);

    if (OiPoulette.openSocket() && OiPoulette.bindSocket() &&
        OiPoulette.listenSetUp())
        OiPoulette.pollAndAccept();

    OiPoulette.closeBeforeExit();

    return EXIT_SUCCESS;
}

// SIGINT is 2 Ctrl C
// SIGQUIT is 3 - Leave default
void sigHandler(int sigNumber) {
    if (sigNumber == SIGINT) {
        g_ServerRunning = false;
    }
}
