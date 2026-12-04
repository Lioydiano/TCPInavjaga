#define main inavjaga_main
#include "../../inavjaga.cpp"
#undef main

#include <cassert>
#include <sys/socket.h>
#include <unistd.h>

class TestClient : public ClientInavjagaGSPIO {
public:
    explicit TestClient(int fd, int sync = -1) { socketfd = fd; syncsocketfd = sync; }
};
class TestServer : public ServerInavjagaGSPIO {
public:
    explicit TestServer(int fd) { socketfd = fd; }
};
class TestLocal : public LocalInavjagaIO {
public:
    int calls = 0;
    int sends = 0;
    MoveEvent getMove(int) override {
        if (calls++ == 0) return {1, 'a'};
        end.store(true);
        return {INAVJAGA_PLAYER_ID_IGNORE, INAVJAGA_CHAR_MOVE_IGNORE};
    }
    void sendMove(MoveEvent) override { ++sends; }
};

void testServerQuitAndOfflineTransition() {
    int sockets[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    auto serverConnection = std::make_shared<TestServer>(sockets[0]);
    std::vector<std::shared_ptr<ServerInavjagaGSPIO>> peers{nullptr, serverConnection};
    ServerLocalInavjagaIO server(peers);
    auto clientConnection = std::make_shared<TestClient>(sockets[1]);
    ClientRemoteInavjagaIO client(clientConnection);

    // A real player quit remains a player move.
    server.sendMove({1, 'Q'});
    MoveEvent playerQuit = client.getMove(100);
    assert(playerQuit.playerId == 1 && playerQuit.move == 'Q');

    // A server quit switches the client offline instead of ending the game.
    Player::localPlayerId = 1;
    server.sendMove({0, 'Q'});
    input<RemoteInavjagaIO>(&client);
    assert(!end.load() && serverDisconnected.load());
    assert(movesBuffer.empty());

    pickUpConstants();
    field = std::make_shared<sista::SwappableField>(WIDTH, HEIGHT);
    auto oldServer = std::make_shared<Player>(sista::Coordinates{3, 5});
    auto local = std::make_shared<Player>(sista::Coordinates{3, 10});
    auto otherClient = std::make_shared<Player>(sista::Coordinates{3, 15});
    oldServer->dead = true;
    Player::localPlayer = local;
    Player::players = {oldServer, local, otherClient};
    field->addPawn(oldServer);
    field->addPawn(local);
    field->addPawn(otherClient);
    movesBuffer.push({0, 'a'});
    movesBuffer.push({1, 'a'});
    enterOfflineMode();
    assert(!Player::players[0] && Player::players[1] == local && !Player::players[2]);
    assert(field->isFree({3, 5}) && field->isFree({3, 15}));
    processMoves();
    assert(local->getCoordinates().x == 9);

    TestLocal localInput;
    input<LocalInavjagaIO>(&localInput);
    assert(localInput.sends == 0 && movesBuffer.size() == 1);
    processMoves();
    assert(local->getCoordinates().x == 8);
    end.store(false);
    Archer::spawning = std::bernoulli_distribution(0);
    Worm::spawning = std::bernoulli_distribution(0);
    fullProcessFrame(0);
    assert(!end.load() && Player::localPlayer == local);
    close(sockets[0]);
    close(sockets[1]);
}

void testConnectionLossEntersOfflineMode() {
    int sockets[2];
    end.store(false);
    serverDisconnected.store(false);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    auto lostServer = std::make_shared<TestClient>(sockets[0]);
    ClientRemoteInavjagaIO lostServerIO(lostServer);
    close(sockets[1]);
    input<RemoteInavjagaIO>(&lostServerIO);
    assert(serverDisconnected.load() && !end.load());
    close(sockets[0]);
}

void testSyncSocketEofReturnsEmptyData() {
    int sockets[2];
    int sync[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sync) == 0);
    TestClient syncClient(sockets[0], sync[0]);
    close(sync[1]);
    assert(syncClient.recvSyncData(100).empty());
    close(sync[0]);
    close(sockets[0]);
    close(sockets[1]);
}

int main() {
    testServerQuitAndOfflineTransition();
    testConnectionLossEntersOfflineMode();
    testSyncSocketEofReturnsEmptyData();
}
