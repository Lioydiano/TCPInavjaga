#include "include/cross_platform.hpp"
#include "inavjaga.hpp"
#include "src/serialize.hpp"
#include <sstream>
#include <algorithm>
#include <memory>
#include <future>
#include <thread>
#include <chrono>
#include <mutex>
#include <stack>
#include <iostream>
#include <atomic>
#include <random>
#include <queue>
#include <map>

std::shared_ptr<Player> Player::localPlayer;
std::vector<std::shared_ptr<Player>> Player::players;
std::vector<std::shared_ptr<Wall>> Wall::walls;
std::vector<std::shared_ptr<Bullet>> Bullet::bullets;
std::vector<std::shared_ptr<EnemyBullet>> EnemyBullet::enemyBullets;
std::vector<std::shared_ptr<Chest>> Chest::chests;
std::vector<std::shared_ptr<Portal>> Portal::portals;
std::vector<std::shared_ptr<Mine>> Mine::mines;
std::vector<std::shared_ptr<Archer>> Archer::archers;
std::vector<std::shared_ptr<WormBody>> WormBody::wormBodies;
std::vector<std::shared_ptr<Worm>> Worm::worms;

std::bernoulli_distribution dumbMoveDistribution(DUMB_MOVE_PROBABILITY);

std::shared_ptr<sista::SwappableField> field;
sista::Cursor cursor;
sista::Border border(
    '@', {
        RGB_ROCKS_FOREGROUND,
        RGB_ROCKS_BACKGROUND,
        sista::Attribute::BRIGHT
    }
);
std::priority_queue<MoveEvent> movesBuffer = std::priority_queue<MoveEvent>();
std::string gameState = std::string();
const size_t pastGameStatesBufferSize = 20; // Supporting up to 2s of latency
std::string pastGameStates[pastGameStatesBufferSize] = {std::string()};
std::mutex movesBufferMutex = std::mutex();
std::mutex streamMutex = std::mutex();
std::mutex stderrMutex = std::mutex();
bool speedup = false;
int lastDeathFrame = 0;
std::atomic<bool> end{false};
std::atomic<bool> serverDisconnected{false};


int main(int argc, char* argv[]) {
    #ifdef __APPLE__
        term_echooff();
    #endif
    /// @warning I changed this one
    std::ios_base::sync_with_stdio(true);
    sista::resetAnsi(); // Reset the settings

    if (argc < 4) {
        std::cerr << "The correct format is: ./inavjaga[Server] <ip-address> <moves-tcp-port> <sync-tcp-port>" << std::endl;
        return 1;
    }

    #if SERVER
    pickUpConstants();
    field = std::make_shared<sista::SwappableField>(WIDTH, HEIGHT);
    sista::Coordinates spawn = sista::Coordinates(SPAWN_COORDINATES_Y, SPAWN_COORDINATES_X);
    Player::localPlayer = std::make_shared<Player>(spawn);
    Player::localPlayer->respawnCoordinates = {RESPAWN_COORDINATES_Y, RESPAWN_COORDINATES_X};
    Player::localPlayer->setSettings(Player::localPlayerStyle);
    Player::localPlayer->mode = Player::Mode::BULLET;
    Player::players.push_back(Player::localPlayer);
    field->addPawn(Player::localPlayer);
    #if INTRO
    intro();
    #endif
    #if TUTORIAL
    tutorial();
    #endif
    #endif // The client instead will get its ID from the server

    #if CLIENT
    std::shared_ptr<ClientInavjagaGSPIO> connectionToServer = connectClientToServer(
        socket(AF_INET, SOCK_STREAM, IPPROTO_TCP),
        socket(AF_INET, SOCK_STREAM, IPPROTO_TCP),
        argv[1], argv[2], argv[3]
    );
    #elif SERVER
    int serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int serverSyncSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    bindServerSocketToPort(serverSocket, argv[1], argv[2]);
    bindServerSocketToPort(serverSyncSocket, argv[1], argv[3]);
    std::vector<std::shared_ptr<ServerInavjagaGSPIO>> clientConnections = waitForConnections(serverSocket, serverSyncSocket);
    #endif
    // This is just the stage in which we have established connections, but the handshake still misses

    #if SERVER
    uint32_t seed = randomDevice();
    #if DEBUG
    {
        std::unique_lock lock(stderrMutex);
        std::cerr << "The seed is " << seed << std::endl;
    }
    #endif
    for (std::shared_ptr<ServerInavjagaGSPIO> clientConnection : clientConnections) {
        if (clientConnection == nullptr) continue;
        clientConnection->sendRandomSeed(seed);
    }
    for (size_t i = 1; i < clientConnections.size();) {
        if (!clientConnections[i]->waitYes(2000)) {
            std::cerr << "No acknowledgment received from client " << clientConnections[i].get() << std::endl;
            clientConnections[i]->closeConnections();
            clientConnections.erase(clientConnections.begin() + i);
        } else {
            ++i;
        }
    }
    #elif CLIENT
    uint32_t seed;
    while (true) {
        try {
            seed = connectionToServer->recvRandomSeed(1000);
            break;
        } catch (std::runtime_error& e) {
            std::cerr << e.what() << std::endl;
        }
    }
    connectionToServer->sendYes();
    #if DEBUG
    {
        std::unique_lock lock(stderrMutex);
        std::cerr << "Random seed is " << seed << std::endl;
    }
    #endif
    #endif
    rng.seed(seed);

    #if SERVER
    for (size_t i = 1; i < clientConnections.size();) {
        auto& clientConnection = clientConnections[i];
        if (!clientConnection->sendConstants()) {
            clientConnection->closeConnections();
            clientConnections.erase(clientConnections.begin() + i);
            continue;
        }
        sista::Coordinates spawn_client = negotiateCoordinates(field, clientConnection);
        Player::players.push_back(std::make_shared<Player>(spawn_client));
        Player::players.back()->id = Player::players.size() - 1;
        Player::players.back()->respawnCoordinates = spawn_client;
        Player::players.back()->mode = Player::Mode::BULLET;
        field->addPawn(Player::players.back());
        ++i;
    }
    for (size_t i = 0; i < clientConnections.size(); i++) {
        if (clientConnections[i] == nullptr) continue;
        clientConnections[i]->sendPlayers(Player::players, i);
    }
    std::vector<player_id_t> nonReady;
    for (size_t i = 0; i < clientConnections.size(); i++) {
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Connection number " << i << " is " << clientConnections[i].get() << std::endl;
        }
        #endif
        if (clientConnections[i] == nullptr) continue;
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Player number " << i << " is " << Player::players[i]->getCoordinates().x << std::endl;
        }
        #endif
        if (!clientConnections[i]->recvReady()) {
            Player::players[i]->connected = false;
            clientConnections[i] = nullptr;
            nonReady.push_back(i);
        }
    }
    for (size_t i = 0; i < nonReady.size(); i++) {
        field->removePawn(Player::players[nonReady[i]].get());
    }
    for (size_t i = 1; i < Player::players.size(); i++) {
        if (!Player::players[i]->connected) {
            for (size_t j = 0; j < clientConnections.size(); j++) {
                if (clientConnections[j] == nullptr) continue;
                clientConnections[j]->sendMove(MoveEvent{(player_id_t)i, 'Q'});
            }
            break;
        }
    }
    #elif CLIENT
    std::map<std::string, std::variant<int, float>> constants = connectionToServer->recvConstants();
    connectionToServer->sendYes();
    setConstantsToReceivedValues(constants);
    field = std::make_shared<sista::SwappableField>(WIDTH, HEIGHT);
    placeClientPlayer(connectionToServer);
    // This will also place the Player::localPlayer in the right position and assign the Id to it
    Player::players = connectionToServer->recvPlayers();
    for (size_t i = 0; i < Player::players.size(); i++) {
        if (Player::players[i] == nullptr) continue;
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Processing player " << i << " with identifier " << Player::players[i]->id << std::endl;
        }
        #endif
        if (i != Player::localPlayerId) {
            #if DEBUG
            {
                std::unique_lock lock(stderrMutex);
                std::cerr << "Consider that the local player ID is " << Player::localPlayerId << std::endl;
                std::cerr << "Added to players, will try to insert at {y," << Player::players[i]->getCoordinates().x << std::endl;
            }
            #endif
            field->addPawn(Player::players[i]);
        }
    }
    connectionToServer->sendReady();
    #endif

    generateTunnels();
    spawnInitialEnemies();
    sista::clearScreen(true);
    field->print(border);

    LocalInavjagaIO* localIO;
    RemoteInavjagaIO* remoteIO;
    #if CLIENT
    localIO = new ClientLocalInavjagaIO(connectionToServer);
    remoteIO = new ClientRemoteInavjagaIO(connectionToServer);
    #elif SERVER
    localIO = new ServerLocalInavjagaIO(clientConnections);
    remoteIO = new ServerRemoteInavjagaIO(clientConnections);
    #endif
    std::thread localInputThread(input<LocalInavjagaIO>, localIO);
    std::thread remoteInputThread(input<RemoteInavjagaIO>, remoteIO);

    auto start = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> delta;
    #if CLIENT
    bool offline = false;
    #endif
    for (int i=0; !end; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(
            ((int)(FRAME_DURATION / (std::pow(1 + (int)speedup, 2))))
            - std::chrono::duration_cast<std::chrono::milliseconds>(delta).count()
        )); // If there is speedup, the waiting time is reduced by a factor of 4

        #if DEBUG
        {
            delta = std::chrono::high_resolution_clock::now() - start;
            std::unique_lock stderrLock(stderrMutex);
            std::cerr << "Frame number " << i << " took " 
                      << std::chrono::duration_cast<std::chrono::milliseconds>(delta).count()
                      << "ms" << std::endl;
        }
        #endif
        start = std::chrono::high_resolution_clock::now();

        #if CLIENT
        if (serverDisconnected.load() && !offline) {
            enterOfflineMode();
            offline = true;
        }
        #endif
        fullProcessFrame(i);

        if (Player::localPlayer->inventory.meat < 0) {
            // Starvation ends the game locally; notify the other players.
            #if CLIENT
            if (!serverDisconnected.load())
            #endif
                localIO->sendMove(MoveEvent{Player::localPlayerId, 'Q'});
            break;
        }

        {
            delta = std::chrono::high_resolution_clock::now() - start;
            gameState = std::to_string(i) + "," + serialize(rng) + "," + serializeGameState();
            delta = std::chrono::high_resolution_clock::now() - start;
            #if DEBUG
            {
                std::unique_lock stderrLock(stderrMutex);
                std::cerr << "\tWhile getting to the serialized game state on frame " << i << " took " 
                        << std::chrono::duration_cast<std::chrono::microseconds>(delta).count()
                        << "µs" << std::endl;
            }
            #endif
            #if CLIENT
            pastGameStates[i % pastGameStatesBufferSize] = gameState;
            #endif
            #if DEBUG
            {
                std::unique_lock stderrLock(stderrMutex);
                std::cerr << "gameState stored" << std::endl;
            }
            #endif
            #if CLIENT
            if (!serverDisconnected.load()) {
                if (int rc = recvUpdates(remoteIO); rc >= 0) {
                    i = rc;
                }
            }
            #elif SERVER
            updateClients(remoteIO);
            #endif
            delta = std::chrono::high_resolution_clock::now() - start;
            #if DEBUG
            {
                std::unique_lock stderrLock(stderrMutex);
                std::cerr << "\tWhile sending/receiving the game state on frame " << i << " took " 
                        << std::chrono::duration_cast<std::chrono::microseconds>(delta).count()
                        << "µs" << std::endl;
            }
            #endif
        }

        std::flush(std::cout);
        delta = std::chrono::high_resolution_clock::now() - start;
        #if DEBUG
        {
            std::unique_lock stderrLock(stderrMutex);
            std::cerr << "\tFrame number " << i << " took " 
                      << std::chrono::duration_cast<std::chrono::microseconds>(delta).count()
                      << "µs" << std::endl;
        }
        #endif
    }

    end.store(true); // Needed to ensure the input function returns and the thread localInputThread gets joined
    deallocateAll();
    localInputThread.join();
    remoteInputThread.join();
    field->clear();
    cursor.goTo(72, 0); // Move the cursor to the bottom of the screen, so the terminal is not left in a weird state
    std::this_thread::sleep_for(std::chrono::seconds(1)); // Give the time to see the final screen
    flushInput();
    getch();
    #ifdef __APPLE__
        tcsetattr(0, TCSANOW, &orig_termios);
    #endif
}

bool endConditions() {
    // Check for enemies in the top right corner area
    for (unsigned short row = 0; row < TUNNEL_UNIT * 2; row++) {
        for (unsigned short column = WIDTH - 1; column >= WIDTH - TUNNEL_UNIT * 2; column--) {
            if (field->isOccupied(row, column)) {
                if (((Entity*)field->getPawn(row, column))->type == Type::ARCHER
                    || ((Entity*)field->getPawn(row, column))->type == Type::WORM_HEAD) {
                    printEndInformation(EndReason::TOUCHDOWN);
                    return true;
                }
            }
        }
    }
    return false;
}

void processMoves() {
    std::unique_lock lock(movesBufferMutex);
    while (!movesBuffer.empty()) {
        MoveEvent current = movesBuffer.top();
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "{" << current.playerId << ", " << current.move << "}" << std::endl;;
        }
        #endif
        movesBuffer.pop();
        act(current);
    }
}

void processFrame() {
    for (int k = 0; k < BULLET_SPEED; k++) {
        // move player bullets
        for (unsigned j = 0; j < Bullet::bullets.size(); j++) {
            Bullet* bullet = Bullet::bullets[j].get();
            if (bullet == nullptr) continue;
            if (bullet->collided) continue;
            bullet->move();
        }
        // collect collided player bullets, then remove them (safe even if remove() mutates Bullet::bullets)
        {
            std::vector<std::shared_ptr<Bullet>> to_remove;
            for (auto &bp : Bullet::bullets) {
                Bullet* bullet = bp.get();
                if (bullet && bullet->collided) to_remove.push_back(bp);
            }
            for (auto &bp : to_remove) bp->remove();
        }

        // move enemy bullets
        for (unsigned j = 0; j < EnemyBullet::enemyBullets.size(); j++) {
            EnemyBullet* bullet = EnemyBullet::enemyBullets[j].get();
            if (bullet == nullptr) continue;
            if (bullet->collided) continue;
            bullet->move();
        }
        // collect collided enemy bullets, then remove them
        {
            std::vector<std::shared_ptr<EnemyBullet>> to_remove;
            for (auto &bp : EnemyBullet::enemyBullets) {
                EnemyBullet* bullet = bp.get();
                if (bullet && bullet->collided) to_remove.push_back(bp);
            }
            for (auto &bp : to_remove) bp->remove();
        }
    }
    for (unsigned j = 0; j < Mine::mines.size(); j++) {
        if (j >= Mine::mines.size()) break;
        Mine* mine = Mine::mines[j].get();
        if (mine->triggered) {
            if (Mine::explosion(rng)) {
                mine->explode();
            }
        }
    }
    for (auto archer : Archer::archers) {
        if (Archer::moving(rng)) {
            archer->move();
        }
        if (Archer::shooting(rng)) {
            archer->shoot();
        }
    }
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "Before processing all the worms in processFrame" << std::endl;
    }
    #endif
    for (unsigned j = 0; j < Worm::worms.size(); j++) {
        Worm* worm = Worm::worms[j].get();
        if (worm == nullptr) continue;
        if (worm->collided) continue;
        if (Worm::turning(rng)) {
            worm->turn();
        }
        if (Worm::moving(rng)) {
            worm->move();
        }
    }
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "After processing all the worms in processFrame" << std::endl;
    }
    #endif
    for (auto &wp : Worm::worms) {
        Worm* worm = wp.get();
        if (worm && worm->collided) {
            worm->die();
        }
    }
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "After killing all the collided worms in processFrame" << std::endl;
        for (size_t i = 0; i < Worm::worms.size(); i++) {
            std::cerr << "\t[" << i << "] " << Worm::worms[i] << std::endl;
        }
    }
    #endif
    for (unsigned j = 0; j < Mine::mines.size(); j++) {
        if (j >= Mine::mines.size()) break;
        Mine* mine = Mine::mines[j].get();
        if (!mine->triggered) {
            for (int k=-MINE_SENSITIVITY_RADIUS; k<=MINE_SENSITIVITY_RADIUS; k++) {
                for (int h=-MINE_SENSITIVITY_RADIUS; h<=MINE_SENSITIVITY_RADIUS; h++) {
                    if (k == 0 && h == 0) continue;
                    sista::Coordinates target = mine->getCoordinates() + sista::Coordinates(k, h);
                    if (field->isOutOfBounds(target)) {
                        continue;
                    } else if (field->isOccupied(target)) {
                        Entity* entity = (Entity*)field->getPawn(target);
                        if (entity->type == Type::WORM_HEAD) {
                            mine->trigger();
                        }
                    }
                }
            }
        }
    }
    if (!Wall::walls.empty() && Wall::wearing(rng)) {
        for (int j = 0; j < DAMAGED_WALLS_COUNT; j++) {
            if (Wall::walls.empty()) break;
            int index = std::uniform_int_distribution<int>(0, Wall::walls.size() - 1)(rng);
            Wall::walls[index]->takeHit();
        }
    }
}

bool revivePlayers() {
    bool localPlayerDied = false;
    for (size_t p = 0; p < Player::players.size(); p++) {
        if (Player::players[p] == nullptr) continue;
        if (Player::players[p]->dead) {
            processDeath(Player::players[p]);
            Player::players[p]->dead = false;
            if (p == Player::localPlayerId) {
                localPlayerDied = true;
            }
        }
    }
    return localPlayerDied;
}

void processDeath(std::shared_ptr<Player> player) {
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "Before locking the streamMutex in processDeath" << std::endl;
    }
    #endif
    std::unique_lock<std::mutex> lock(streamMutex);
    sista::Coordinates deathCoordinates = player->getCoordinates();
    field->movePawn(player.get(), player->respawnCoordinates);
    if (DROP_INVENTORY_ON_DEATH) {
        std::shared_ptr<Chest> c = std::make_shared<Chest>(
            deathCoordinates, Inventory{
                player->inventory.clay,
                player->inventory.bullets,
                0
            }
        );
        Chest::chests.push_back(c);
        field->addPrintPawn(c);
    }
    player->inventory.clay = 0;
    player->inventory.bullets = 0;
}

void fullProcessFrame(int i) {
    if (revivePlayers()) {
        lastDeathFrame = i;
    }
    if (lastDeathFrame && i - lastDeathFrame == 20) {
        // After 20 frames it deletes the death reason
        std::unique_lock<std::mutex> lock(streamMutex); // Lock stays until scope ends
        reprint();
    }

    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "Before locking the streamMutex in fullProcessFrame" << std::endl;
    }
    #endif
    std::unique_lock<std::mutex> lock(streamMutex); // Lock stays until scope ends
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "After locking the streamMutex in fullprocessFrame" << std::endl;
    }
    #endif
    processMoves();
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "After processing all the moves in fullprocessFrame" << std::endl;
    }
    #endif
    processFrame();
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "After processing all the frame in fullprocessFrame" << std::endl;
    }
    #endif
    if (i % MEAT_DURATION_PERIOD == MEAT_DURATION_PERIOD - 1) {
        for (std::shared_ptr<Player> player : Player::players) {
            if (player == nullptr) continue;
            #if DEBUG
            std::unique_lock stderrLock(stderrMutex);
            std::cerr << "Decreasing the meat of " << player << " to " << player->inventory.meat - 1 << std::endl; 
            #endif
            player->inventory.meat--;
        }
    }
    spawnEnemies();
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "After spawning all the enemies in fullprocessFrame" << std::endl;
    }
    #endif
    printSideInstructions(i);
    // Check for negative amount of meat
    if (Player::localPlayer->inventory.meat < 0) {
        printEndInformation(EndReason::STARVED);
        Player::localPlayer->dead = true;
        end.store(true);
    }
    if (endConditions()) {
        end.store(true);
    }
}

void updateClients(RemoteInavjagaIO* remote_) {
    ServerRemoteInavjagaIO* remote = (ServerRemoteInavjagaIO*)remote_;
    if (gameState.empty()) return; // We haven't gone over a frame yet
    remote->sendGameStateToAll(gameState);
}

inline void rtrimGameState(std::string &s) {
    s.erase(std::find_if(s.rbegin(), s.rend(), [](unsigned char ch) {
        return ch == classTermination[0];
    }).base(), s.end());
}

/** @brief Receives updates from the server containing a full snapshot of the game state
 * @retval -1 When the return value should be ignored since the frame number has not be altered
 * @return The current frame, value to be assigned to i
 */
int recvUpdates(RemoteInavjagaIO* remote_) {
    ClientRemoteInavjagaIO* remote = (ClientRemoteInavjagaIO*)remote_;
    std::string serverGameState;
    serverGameState = remote->recvGameState();
    // Once the server is disconnected, any further updates from it shall be ignored
    if (serverDisconnected.load()) return -1;
    rtrimGameState(serverGameState); // To cut out garbage in the string
    #if DEBUG
    {
        std::unique_lock lock(stderrMutex);
        std::cerr << "The srv game state is: " << serverGameState << std::endl;
    }
    #endif
    #if DEBUG
    {
        std::unique_lock lock(stderrMutex);
        std::cerr << "\tThe game state is: " << gameState << std::endl;
    }
    #endif
    if (serverGameState.empty()) return -1;
    if (serverGameState == gameState) return -1;
    #if DEBUG
    {
        std::unique_lock lock(stderrMutex);
        std::cerr << "The game state did not match with the server, latency might be there" << std::endl;
    }
    #endif
    // Parsing the frame number from the server
    std::istringstream isServer(serverGameState);
    std::string frameString;
    std::getline(isServer, frameString, ',');
    if (std::empty(frameString) || !std::isalnum(frameString[0])) {
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "We received absolute emptiness from the server on the synchronization channel" << std::endl;
        }
        #endif
        return -1;
    }
    int serverFrame = std::stoi(frameString);
    // Parsing the frame number from the client
    std::istringstream isClient(gameState);
    std::getline(isClient, frameString, ',');
    if (std::empty(frameString) || !std::isalnum(frameString[0])) {
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "The client has an absolutely empty or malformed game state" << std::endl;
            std::cerr << gameState << std::endl;
        }
        #endif
        return -1;
    }
    int clientFrame = std::stoi(frameString);
    if (clientFrame == serverFrame) {
        // This means that there is a mismatch and there will be some work to do
        if (bool changed = restoreGameState(serverGameState, gameState); changed) {
            pastGameStates[serverFrame % pastGameStatesBufferSize] = serverGameState;
            gameState = serverGameState;
            reprint();
            return serverFrame;
        }
        return -1;
    } else if (clientFrame < serverFrame) {
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Somehow we are " << serverFrame - clientFrame << " frames behind the server" << std::endl;
        }
        #endif
        return -1;
    } else {
        if (pastGameStates[serverFrame % pastGameStatesBufferSize] == serverGameState) {
            // This means we are just some frames ahead, we can keep on going
            #if DEBUG
            {
                std::unique_lock lock(stderrMutex);
                std::cerr << "Because of latency, we are " << clientFrame - serverFrame << " frames ahead of the server" << std::endl;
            }
            #endif
            return -1;
        } else {
            // This means that we lost synchronization some frames ago
            /// @note we assume that latency cannot be greater than 
            /// pastGameStatesBufferSize * FRAME_DURATION milliseconds
            restoreGameState(serverGameState, gameState);
            pastGameStates[serverFrame % pastGameStatesBufferSize] = serverGameState;
            for (int i = serverFrame + 1; i <= clientFrame; i++) {
                fullProcessFrame(i);
                pastGameStates[i % pastGameStatesBufferSize] = std::to_string(i)
                    + "," + serialize(rng)
                    + "," + serializeGameState();
            }
            gameState = pastGameStates[clientFrame % pastGameStatesBufferSize];
            reprint();
            return clientFrame;
        }
    }
}

/** @brief Restores the mismatching entities from a string
 * @param serverGameState A string in the format output by `splitGameState`
 * @cite serialize.cpp
 * @note Refer to serializeGameState for reverse implementation details
 * @warning Will not restore the Player positions unless there is any other mismatch
 * @return Whether the game state has been restored or ignored
 */
bool restoreGameState(
    const std::map<Type, std::string>& serverGameState,
    const std::map<Type, bool>& mismatchingEntityType
) {
    bool somethingChanged = false;
    #if DEBUG
    std::map<Type, std::string> clientGameState = splitGameState(gameState);
    #endif
    if (mismatchingEntityType.at(Type::ARCHER)) {
        somethingChanged = true;
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Server archers: " << serverGameState.at(Type::ARCHER) << std::endl;
            std::cerr << "Client archers: " << clientGameState.at(Type::ARCHER) << std::endl;
        }
        #endif
        removeEntityType(Archer::archers);
    }
    if (mismatchingEntityType.at(Type::BULLET)) {
        somethingChanged = true;
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Server bullets: " << serverGameState.at(Type::BULLET) << std::endl;
            std::cerr << "Client bullets: " << clientGameState.at(Type::BULLET) << std::endl;
        }
        #endif
        removeEntityType(Bullet::bullets);
    }
    if (mismatchingEntityType.at(Type::CHEST)) {
        somethingChanged = true;
        removeEntityType(Chest::chests);
    }
    if (mismatchingEntityType.at(Type::ENEMY_BULLET)) {
        somethingChanged = true;
        removeEntityType(EnemyBullet::enemyBullets);
    }
    if (mismatchingEntityType.at(Type::MINE)) {
        somethingChanged = true;
        removeEntityType(Mine::mines);
    }
    if (mismatchingEntityType.at(Type::PORTAL)) {
        somethingChanged = true;
        removeEntityType(Portal::portals);
    }
    if (mismatchingEntityType.at(Type::WALL)) {
        somethingChanged = true;
        removeEntityType(Wall::walls);
    }
    if (mismatchingEntityType.at(Type::WORM_HEAD)) {
        somethingChanged = true;
        removeEntityType(Worm::worms);
    }
    if (somethingChanged && mismatchingEntityType.at(Type::PLAYER)) {
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Server players: " << serverGameState.at(Type::PLAYER) << std::endl;
            std::cerr << "Client players: " << clientGameState.at(Type::PLAYER) << std::endl;
        }
        #endif
        removeEntityType(Player::players);
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Removing the players is fine" << std::endl;
        }
        #endif
    }
    if (mismatchingEntityType.at(Type::ARCHER)) {
        deserializeEntities<Archer>(serverGameState.at(Type::ARCHER));
    }
    if (mismatchingEntityType.at(Type::BULLET)) {
        deserializeEntities<Bullet>(serverGameState.at(Type::BULLET));
    }
    if (mismatchingEntityType.at(Type::CHEST)) {
        deserializeEntities<Chest>(serverGameState.at(Type::CHEST));
    }
    if (mismatchingEntityType.at(Type::ENEMY_BULLET)) {
        deserializeEntities<EnemyBullet>(serverGameState.at(Type::ENEMY_BULLET));
    }
    if (mismatchingEntityType.at(Type::MINE)) {
        deserializeEntities<Mine>(serverGameState.at(Type::MINE));
    }
    if (mismatchingEntityType.at(Type::PORTAL)) {
        deserializeEntities<Portal>(serverGameState.at(Type::PORTAL));
    }
    if (mismatchingEntityType.at(Type::WALL)) {
        deserializeEntities<Wall>(serverGameState.at(Type::WALL));
    }
    if (mismatchingEntityType.at(Type::WORM_HEAD)) {
        deserializeEntities<Worm>(serverGameState.at(Type::WORM_HEAD));
        for (std::shared_ptr<Worm> worm : Worm::worms) {
            for (std::shared_ptr<WormBody> wormBody : worm->body) {
                WormBody::wormBodies.push_back(wormBody);
                field->addPawn(wormBody);
            }
        }
    }
    if (somethingChanged && mismatchingEntityType.at(Type::PLAYER)) {
        deserializeEntities<Player>(serverGameState.at(Type::PLAYER));
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "Adding the players is fine" << std::endl;
        }
        #endif
        Player::localPlayer = Player::players[Player::localPlayerId];
        Player::localPlayer->setSettings(Player::localPlayerStyle);
    }
    return somethingChanged;
}

template <class T>
void removeEntityType(std::vector<std::shared_ptr<T>> entities) {
    for (size_t e = 0; e < entities.size(); e++) {
        if (std::is_same<T, Worm>::value) {
            std::vector<std::shared_ptr<WormBody>> wormBodies = 
                std::dynamic_pointer_cast<Worm>(entities[e])->body;
            for (size_t i = 0; i < wormBodies.size(); i++) {
                wormBodies[i]->remove();
            }
        }
        if (entities[e] != nullptr) {
            field->erasePawn(entities[e].get());
        }
    }
    T::entities->clear();
}

bool restoreGameState(
    const std::string& serverGameState,
    const std::string& clientGameState
) {
    std::map<Type, std::string> splitServerState = splitGameState(serverGameState);
    std::map<Type, std::string> splitClientState = splitGameState(clientGameState);
    // #if DEBUG
    // {
    //     std::unique_lock lock(stderrMutex);
    //     std::cerr << "\tServer: " << serverGameState << "\n\tClient: " << clientGameState << std::endl;
    // }
    // #endif
    std::map<Type, bool> mismatches = compareGameStates(splitServerState, splitClientState);
    if (restoreGameState(splitServerState, mismatches)) {
        std::istringstream state(serverGameState);
        std::string frameString; // We are lk trashing this anyway
        std::getline(state, frameString, ',');
        state >> rng; // Restoring the rng state to the server's, because the overload didn't
        return true;
    }
    return false;
}

/** @brief Restores the field and the entities from a string
 * @param serverGameState A string in the format defined by serializeGameState
 * @cite serialize.cpp
 * @note Refer to serializeGameState for reverse implementation details
 */
void restoreGameState(const std::string& serverGameState) {
    std::istringstream state(serverGameState);
    #if DEBUG
    {
        std::unique_lock lock(stderrMutex);
        std::cerr << "Restoring the game state to \n\t"
            << serverGameState.substr(0, 20) << "..." << std::endl;
    }
    #endif
    {
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "\t- Waiting to obtain the streamMutex at restoreGameState" << std::endl;
        }
        #endif
        std::unique_lock lock(streamMutex);
        deallocateAll();
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "\t- Cleared the vectors" << std::endl;
        }
        #endif
        field->clear();
        #if DEBUG
        {
            std::unique_lock lock(stderrMutex);
            std::cerr << "\t- Cleared the field" << std::endl;
        }
        #endif
    }

    std::string frameString; // We are lk trashing this anyway
    std::getline(state, frameString, ',');

    state >> rng; // We restore the rng state
    char _;
    state >> _ >> _; // Comma and classTermination
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "Before locking the streamMutex in restoreGameState" << std::endl;
    }
    #endif
    std::unique_lock lock(streamMutex);
    #if DEBUG
    {
        std::unique_lock<std::mutex> lock(stderrMutex); // Lock stays until scope ends
        std::cerr << "After locking the streamMutex in restoreGameState" << std::endl;
    }
    #endif
    std::map<Type, std::string> entities = splitGameState(state);
    deserializeEntities<Archer>(entities[Type::ARCHER]);
    deserializeEntities<Bullet>(entities[Type::BULLET]);
    deserializeEntities<Chest>(entities[Type::CHEST]);
    deserializeEntities<EnemyBullet>(entities[Type::ENEMY_BULLET]);
    deserializeEntities<Mine>(entities[Type::MINE]);
    deserializeEntities<Player>(entities[Type::PLAYER]);
    Player::localPlayer = Player::players[Player::localPlayerId];
    Player::localPlayer->setSettings(Player::localPlayerStyle);
    #if DEBUG
    {
        std::unique_lock lock(stderrMutex);
        for (auto player : Player::players) {
            if (player == nullptr) continue;
            std::cerr << "\tPlayer " << player << " has id=" << player->id << std::endl;
        }
    }
    #endif
    deserializeEntities<Portal>(entities[Type::PORTAL]);
    deserializeEntities<Wall>(entities[Type::WALL]);
    deserializeEntities<Worm>(entities[Type::WORM_HEAD]);
    for (std::shared_ptr<Worm> worm : Worm::worms) {
        for (std::shared_ptr<WormBody> wormBody : worm->body) {
            WormBody::wormBodies.push_back(wormBody);
            field->addPawn(wormBody);
        }
    }
}

template <class T>
void deserializeEntities(const std::string& entities) {
    std::istringstream entitiesStream(entities);
    std::string entity;
    for (int counter = 0; std::getline(entitiesStream, entity, ';'); counter++) {
        std::shared_ptr<T> entityObject = deserialize<T>(entity);
        T::entities->push_back(entityObject);
        field->addPawn(entityObject);
        if (std::is_same<T, Portal>::value) {
            if (counter % 2 == 1) {
                (*Portal::entities)[counter - 1]->exit = (*Portal::entities)[counter];
                (*Portal::entities)[counter]->exit = (*Portal::entities)[counter - 1];
            }
        }
    }
}

void intro() {
    #if defined(__linux__)
    std::future<int> future = std::async([](){ return static_cast<int>(getch()); });
    std::chrono::duration refresh = std::chrono::milliseconds(FRAME_DURATION);
    #elif defined(_WIN32)
    std::future<int> future = std::async(getch);
    // Lower refresh rate for Windows to contain the flickering effect in the terminal
    std::chrono::duration refresh = std::chrono::milliseconds(FRAME_DURATION * 10);
    #elif defined(__APPLE__)
    std::future<int> future = std::async(getchar);
    std::chrono::duration refresh = std::chrono::milliseconds(FRAME_DURATION);
    #endif
    while (true) {
        std::cout << "Make sure that the following hash signs fit the best in a line in your terminal.\n";
        std::cout << "Use ctrl+<minus> and ctrl+<plus> or ctrl+<mouse-scroll> to resize your terminal.\n";
        std::cout << "Maximize your terminal window for an optimal view on the field, then enter any key to proceed.\n";
        field->print(border);
        sista::resetAnsi();
        cursor.goTo(8, (unsigned short)(WIDTH / 2.1));
        std::cout << "Inävjaga";
        cursor.goTo(TUNNEL_UNIT * 3 + 7, TUNNEL_UNIT * 2 + 2);
        Player::playerStyle.apply();
        std::cout << "Inävjaga v" << VERSION;
        cursor.goTo(TUNNEL_UNIT * 3 + 7, (unsigned short)(WIDTH / 2.6));
        sista::resetAnsi();
        sista::setAttribute(sista::Attribute::ITALIC);
        sista::setAttribute(sista::Attribute::FAINT);
        std::cout << " originally by ";
        sista::resetAnsi();
        Player::playerStyle.apply();
        std::cout << AUTHOR << "     " << DATE;
        sista::resetAnsi();
        cursor.goTo(TUNNEL_UNIT * 3 + 9, (unsigned short)(WIDTH / 3.5));
        sista::setAttribute(sista::Attribute::UNDERSCORE);
        std::cout << "https://github.com/FLAK-ZOSO/Inavjaga";
        std::cout << std::flush;

        if (future.wait_for(refresh) == std::future_status::ready) {
            sista::clearScreen(true);
            return;
        }
        sista::clearScreen(true);
    }
}

void tutorial() {
    field->print(border);
    printSideInstructions(0);

    cursor.goTo(TUNNEL_UNIT * 3 + 3 + 1, 4);
    sista::resetAnsi();
    std::cout << "When you want to skip the tutorial, click 'n' at any point";
    cursor.goTo(TUNNEL_UNIT * 3 + 3 + 2, 4);
    std::cout << "To disable it, set TUTORIAL to 0 in constants.hpp and recompile";

    cursor.goTo(TUNNEL_UNIT * 4 + 4, 4);
    sista::resetAnsi();
    std::cout << "You are the ";
    Player::playerStyle.apply();
    std::cout << "$ player";
    sista::resetAnsi();
    std::cout << ", try moving around a bit" << std::endl;

    char input_;
    flushInput();
    for (int i = 0; i < 5; i++) {
        input_ = getch();
        if (movementKeys.find(input_) != movementKeys.end()) {
            act(input_);
        } else if (input_ == 'n') {
            flushInput();
            sista::clearScreen(true);
            return;
        }
        std::cout << std::flush;
    }
    {
        auto a = std::make_shared<Archer>(sista::Coordinates{Player::localPlayer->getCoordinates().y, (unsigned short)(WIDTH - 3 * TUNNEL_UNIT - 1)});
        Archer::archers.push_back(a);
        field->addPrintPawn(a);
    }

    cursor.goTo(TUNNEL_UNIT * 5 + 3 + 1, 4);
    sista::resetAnsi();
    std::cout << "An ";
    Archer::archerStyle.apply();
    std::cout << "Archer";
    sista::resetAnsi();
    std::cout << "! Enter bullet mode and shoot it!" << std::endl;

    flushInput();
    input_ = ' ';
    while (input_ != 'j' && input_ != 'J') {
        input_ = getch();
        if (movementKeys.find(input_) != movementKeys.end())
            continue;
        if (input_ == 'n') {
            flushInput();
            sista::clearScreen(true);
            return;
        } else if (input_ == 'j' || input_ != 'J') {
            act(input_);
        }
        std::cout << std::flush;
    }

    while (!Archer::archers.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(FRAME_DURATION));
        Bullet::bullets[0]->move();
        std::cout << std::flush;
    }

    cursor.goTo(TUNNEL_UNIT * 6 + 3 + 1, 4);
    sista::resetAnsi();
    std::cout << "You can loot its ";
    Chest::chestStyle.apply();
    std::cout << "Chest";
    sista::resetAnsi();
    std::cout << ". Enter collect mode and pick it up." << std::endl;

    while (!Chest::chests.empty()) {
        input_ = getch();
        if (input_ == 'n') {
            flushInput();
            sista::clearScreen(true);
            return;
        }
        act(input_);
        printSideInstructions(0);
        std::cout << std::flush;
    }

    cursor.goTo(TUNNEL_UNIT * 7 + 3, 4);
    sista::resetAnsi();
    std::cout << "Each wall layer can be traversed by you through ";
    Portal::portalStyle.apply();
    std::cout << "& Portals";
    sista::resetAnsi();
    std::cout << std::flush;
    std::this_thread::sleep_for(std::chrono::seconds(1));
    cursor.goTo(TUNNEL_UNIT * 7 + 3 + 1, 4);
    std::cout << "You might also encounter ";
    WormBody::wormBodyStyle.apply();
    std::cout << ">>>>>>>H Snakes";
    sista::resetAnsi();
    std::cout << ", I hope you have good aim.";
    std::cout << std::flush;
    std::this_thread::sleep_for(std::chrono::seconds(3));

    cursor.goTo(TUNNEL_UNIT * 8 + 4, TUNNEL_UNIT * 2 + 3);
    sista::resetAnsi();
    std::cout << "Protect the red area. And don't starve: you consume meat.";
    
    sista::ANSISettings highlight(
        sista::ForegroundColor::RED,
        sista::BackgroundColor::RED,
        sista::Attribute::BLINK
    );
    std::vector<std::shared_ptr<sista::Pawn>> highlightPawns;
    for (int i = 0; i < TUNNEL_UNIT * 2; i++) {
        for (int j = WIDTH - TUNNEL_UNIT * 2; j < WIDTH; j++) {
            auto pawn = std::make_shared<sista::Pawn>(' ', sista::Coordinates{(unsigned short)i, (unsigned short)j}, highlight);
            highlightPawns.push_back(pawn);
            field->addPrintPawn(pawn);
        }
    }
    std::cout << std::flush;
    std::this_thread::sleep_for(std::chrono::seconds(3));
    
    cursor.goTo(TUNNEL_UNIT * 8 + 3 + 4, WIDTH / 3);
    sista::resetAnsi();
    sista::setAttribute(sista::Attribute::ITALIC);
    sista::setAttribute(sista::Attribute::BLINK);
    std::cout << "Press any key to play Inävjaga...";
    std::cout << std::flush;
    std::this_thread::sleep_for(std::chrono::seconds(1));
    flushInput();
    input_ = getch();

    while (!highlightPawns.empty()) {
        field->erasePawn(highlightPawns.back().get());
        highlightPawns.pop_back();
    }

    flushInput();
    sista::clearScreen(true);
}

void printSideInstructions(int i) {
    // Print the inventory
    sista::resetAnsi();
    cursor.goTo(3, WIDTH + 10);
    sista::setAttribute(sista::Attribute::BRIGHT);
    std::cout << "Inventory\n";
    sista::resetAttribute(sista::Attribute::BRIGHT);
    cursor.goTo(4, WIDTH + 10);
    std::cout << "Clay: " << Player::localPlayer->inventory.clay << "   \n";
    cursor.goTo(5, WIDTH + 10);
    std::cout << "Bullets: " << Player::localPlayer->inventory.bullets << "   \n";
    cursor.goTo(6, WIDTH + 10);
    std::cout << "Meat: " << Player::localPlayer->inventory.meat << "   \n";
    cursor.goTo(7, WIDTH + 10);
    std::cout << "Mode: ";
    switch (Player::localPlayer->mode) {
        case Player::Mode::COLLECT:
            std::cout << "Collect";
            break;
        case Player::Mode::BULLET:
            std::cout << "Bullet";
            break;
        case Player::Mode::DUMPCHEST:
            std::cout << "Dump chest";
            break;
        case Player::Mode::TRAP:
            std::cout << "Trap";
            break;
        case Player::Mode::MINE:
            std::cout << "Mine";
            break;
    }
    std::cout << "      ";
    cursor.goTo(10, WIDTH + 10);
    sista::setAttribute(sista::Attribute::BRIGHT);
    std::cout << "Time survived: " << i << "    \n";
    sista::resetAttribute(sista::Attribute::BRIGHT);
    cursor.goTo(11, WIDTH + 10);

    if (i == 0) printKeys();
}
void printKeys() {
    cursor.goTo(12, WIDTH + 10);
    sista::setAttribute(sista::Attribute::BRIGHT);
    std::cout << "Instructions\n";
    sista::resetAttribute(sista::Attribute::BRIGHT);
    cursor.goTo(13, WIDTH + 10);
    std::cout << "Move: \x1b[35mw\x1b[37m | \x1b[35ma\x1b[37m | \x1b[35ms\x1b[37m | \x1b[35md\x1b[37m\n";
    cursor.goTo(14, WIDTH+10);
    std::cout << "Act: \x1b[35mi\x1b[37m | \x1b[35mj\x1b[37m | \x1b[35mk\x1b[37m | \x1b[35ml\x1b[37m\n";
    cursor.goTo(16, WIDTH + 10);
    std::cout << "Collect mode: \x1b[35mc\x1b[37m\n";
    cursor.goTo(17, WIDTH + 10);
    std::cout << "Bullet mode: \x1b[35mb\x1b[37m\n";
    cursor.goTo(18, WIDTH + 10);
    std::cout << "Dump Chest mode: \x1b[35me\x1b[37m\n";
    cursor.goTo(19, WIDTH + 10);
    std::cout << "Place Trap mode: \x1b[35mt\x1b[37m\n";
    cursor.goTo(20, WIDTH + 10);
    std::cout << "Place Mine mode: \x1b[35mm\x1b[37m | \x1b[35m*\x1b[37m\n";
    cursor.goTo(22, WIDTH + 10);
    std::cout << "Speedup mode: \x1b[35m+\x1b[37m | \x1b[35m-\x1b[37m\n";
    cursor.goTo(24, WIDTH + 10);
    std::cout << "Quit: \x1b[35mQ\x1b[37m\n";
}
void reprint() {
    sista::clearScreen(true);
    field->print(border);
    printKeys();
}

void generateTunnels() {
    std::uniform_int_distribution<int> distr(TUNNEL_UNIT * 2, WIDTH-(TUNNEL_UNIT * 2)-1); // Inclusive
    int portalCoordinate;
    for (int row=0; row<HEIGHT; row++) {
        if (row % (TUNNEL_UNIT * 3) == 0 && row + TUNNEL_UNIT * 3 < HEIGHT) {
            for (int i = 0; i < PORTALS_PER_LINE; i++) {
                sista::Coordinates abovePortalCoordinates;
                sista::Coordinates belowPortalCoordinates;
                do {
                    portalCoordinate = distr(rng);
                    abovePortalCoordinates = {
                        static_cast<unsigned short>(row + TUNNEL_UNIT * 2),
                        static_cast<unsigned short>(portalCoordinate)
                    };
                    belowPortalCoordinates = {
                        static_cast<unsigned short>(row + TUNNEL_UNIT * 3 - 1),
                        static_cast<unsigned short>(portalCoordinate)
                    };
                } while (!field->isFree(abovePortalCoordinates) || !field->isFree(belowPortalCoordinates));
                auto abovePortal = std::make_shared<Portal>(abovePortalCoordinates);
                auto belowPortal = std::make_shared<Portal>(belowPortalCoordinates);
                abovePortal->exit = belowPortal;
                belowPortal->exit = abovePortal;
                Portal::portals.push_back(abovePortal);
                Portal::portals.push_back(belowPortal);
                field->addPawn(abovePortal);
                field->addPawn(belowPortal);
            }
        }

        if (row % (TUNNEL_UNIT * 3) >= TUNNEL_UNIT * 2) { // Every two units skipped, one is built
            for (int column=0; column<WIDTH; column++) {
                if (column < TUNNEL_UNIT * 2
                    && (row / TUNNEL_UNIT / 3) % 2 == 0) {
                    // On "even" horizontal tunnels we leave tunnel space on the left
                    column = TUNNEL_UNIT * 2;
                    if (row % (TUNNEL_UNIT * 3) == TUNNEL_UNIT * 3 - 1) {
                        passages[row] = std::vector<int>(TUNNEL_UNIT * 2);
                        std::iota(
                            passages[row].begin(),
                            passages[row].end(), 0
                        );
                        breaches[row] = {};
                    } // One of the breaches in the wall is always the built-in one
                } else if (column >= WIDTH-(TUNNEL_UNIT * 2)
                            && (row / TUNNEL_UNIT / 3) % 2 == 1) {
                    // On "odd" horizontal tunnels we leave tunnel space on the right
                    if (row % (TUNNEL_UNIT * 3) == TUNNEL_UNIT * 3 - 1) {
                        passages[row] = std::vector<int>(TUNNEL_UNIT * 2);
                        std::iota(
                            passages[row].begin(),
                            passages[row].end(),
                            WIDTH - (TUNNEL_UNIT * 2)
                        );
                        breaches[row] = {};
                    } // One of the breaches in the wall is always the built-in one
                    break; // On "odd" horizontal tunnels we leave tunnel space on the right
                }
                if (field->isFree((unsigned short)row, (unsigned short)column)) {
                    auto wcoords = sista::Coordinates((unsigned short)row, (unsigned short)column);
                    auto w = std::make_shared<Wall>(wcoords, INITIAL_WALL_STRENGTH - row / TUNNEL_UNIT / 3);
                    Wall::walls.push_back(w);
                    field->addPawn(w);
                }
            }
        }
    }
}

void spawnInitialEnemies() {
    std::deque<sista::Coordinates> freeBaseCoordinates;
    for (int column = 0; column < WIDTH; column++) {
        sista::Coordinates coords = {
            static_cast<unsigned short>(HEIGHT - 1),
            static_cast<unsigned short>(column)
        };
        if (field->isFree(coords)) {
            freeBaseCoordinates.push_back(coords);
        }
    }
    std::shuffle(freeBaseCoordinates.begin(), freeBaseCoordinates.end(), rng);

    for (int i = 0; i < INITIAL_ARCHERS; i++) {
        auto a = std::make_shared<Archer>(freeBaseCoordinates.front());
        Archer::archers.push_back(a);
        field->addPawn(a);
        freeBaseCoordinates.pop_front();
    }
    for (int i = 0; i < INITIAL_WORMS; i++) {
        auto w = std::make_shared<Worm>(freeBaseCoordinates.front(), Direction::UP);
        Worm::worms.push_back(w);
        field->addPawn(w);
        freeBaseCoordinates.pop_front();
    }
}

void spawnEnemies() {
    std::uniform_int_distribution<int> columnDistribution(0, WIDTH - 1);
    if (Archer::spawning(rng)) {
        sista::Coordinates coords = {
            static_cast<unsigned short>(HEIGHT - 1),
            static_cast<unsigned short>(columnDistribution(rng))
        };
        if (field->isFree(coords)) {
            auto a = std::make_shared<Archer>(coords);
            Archer::archers.push_back(a);
            field->addPrintPawn(a);
        }
    }
    if (Worm::spawning(rng)) {
        sista::Coordinates coords = {
            static_cast<unsigned short>(HEIGHT - 1),
            static_cast<unsigned short>(columnDistribution(rng))
        };
        if (field->isFree(coords)) {
            auto w = std::make_shared<Worm>(coords, Direction::UP);
            Worm::worms.push_back(w);
            field->addPrintPawn(w);
        }
    }
}

/** Takes input and processes the moves.
 * @param io the handler for the input and output sources
 * @note this function is meant to run in a separate thread
 * @note the InavjagaIO object handles the mutex locks on its own
 */
template<typename IO>
void input(IO* io) {
    MoveEvent moveEvent = {INAVJAGA_PLAYER_ID_IGNORE, INAVJAGA_CHAR_MOVE_IGNORE};
    while (!end) {
        moveEvent = io->getMove();
        #if CLIENT
        if constexpr (std::is_same_v<IO, RemoteInavjagaIO>) {
            if (!static_cast<ClientRemoteInavjagaIO*>(io)->isChannelAlive() ||
                (moveEvent.playerId == 0 && moveEvent.move == 'Q')) {
                serverDisconnected.store(true);
                return;
            }
        }
        #endif
        if (moveEvent.playerId == INAVJAGA_PLAYER_ID_IGNORE) {
            moveEvent.playerId = Player::localPlayerId;
        }
        if (end) return;
        if (moveEvent.move == INAVJAGA_CHAR_MOVE_IGNORE) {
            continue;
        }
        if (isAct(moveEvent)) {
            std::unique_lock lock(movesBufferMutex);
            movesBuffer.push(moveEvent);
            #if CLIENT
            // Don't forward a move when you are a client and you received it remotely
            if (std::is_same<IO, RemoteInavjagaIO>::value) continue;
            if (serverDisconnected.load()) continue; // No way to forward the move
            #endif
            #if DEBUG
            auto start = std::chrono::high_resolution_clock::now();
            #endif
            io->sendMove(moveEvent);
            #if DEBUG
            {
                std::unique_lock lock(stderrMutex);
                std::chrono::duration<double> delta = std::chrono::high_resolution_clock::now() - start;
                std::cerr << "Sending a move took "
                          << std::chrono::duration_cast<std::chrono::microseconds>(delta).count()
                          << "µs" << std::endl;
            }
            #endif
        }
    }
}

bool isAct(MoveEvent event) {
    static std::set<char> moves = std::set<char>({
        'w', 'a', 's', 'd',
        'j', 'k', 'l', 'i',
        'c', 'b', 'e', 'm', 'q'
    });
    char move = std::tolower(event.move);
    return moves.count(move) > 0;
}

/** Process an action to the field from a Player
 * \param event the move event to process
 * \return whether the event was a valid one
 */
bool act(MoveEvent event) {
    std::shared_ptr<Player> player = Player::players[event.playerId];
    switch (event.move) {
        case 'w': case 'W': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->move(Direction::UP);
            break;
        }
        case 'a': case 'A': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->move(Direction::LEFT);
            break;
        }
        case 's': case 'S': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->move(Direction::DOWN);
            break;
        }
        case 'd': case 'D': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->move(Direction::RIGHT);
            break;
        }

        case 'j': case 'J': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->shoot(Direction::LEFT);
            break;
        }
        case 'k': case 'K': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->shoot(Direction::DOWN);
            break;
        }
        case 'l': case 'L': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->shoot(Direction::RIGHT);
            break;
        }
        case 'i': case 'I': {
            // std::scoped_lock<std::mutex> lock(streamMutex);
            player->shoot(Direction::UP);
            break;
        }

        case 'c': case 'C':
            player->mode = Player::Mode::COLLECT;
            break;
        case 'b': case 'B':
            player->mode = Player::Mode::BULLET;
            break;
        case 'e': case 'E': case 'q':
            player->mode = Player::Mode::DUMPCHEST;
            break;
        case 'm': case 'M': case '*':
            player->mode = Player::Mode::MINE;
            break;

        case 'Q': /* case 'q': */
            if (event.playerId == Player::localPlayerId) {
                printEndInformation(EndReason::QUIT);
                Player::localPlayer->dead = true;
                end.store(true);
            } else {
                Player::disconnectPlayer(event.playerId);
            }
            break;
        default:
            return false;
    }
    return isAct(event);
}

bool act(char input_) {
    return act(MoveEvent{Player::localPlayerId, input_});
}

void printEndInformation(EndReason endReason) {
    cursor.goTo(HEIGHT, WIDTH + 10);
    
    sista::resetAnsi();
    sista::setAttribute(sista::Attribute::BLINK);
    switch (endReason) {
        case EndReason::EATEN:
            std::cout << "You have been eaten by a ";
            Worm::wormHeadStyle.apply();
            sista::setAttribute(sista::Attribute::BLINK);
            std::cout << "WORM";
            break;
        case EndReason::QUIT:
            std::cout << "You quit the game with the capital 'Q' key";
            break;
        case EndReason::SHOT:
            std::cout << "You have been shot with a ";
            EnemyBullet::enemyBulletStyle.apply();
            sista::setAttribute(sista::Attribute::BLINK);
            std::cout << "BULLET";
            break;
        case EndReason::STABBED:
            std::cout << "You have been stabbed by an ";
            Archer::archerStyle.apply();
            sista::setAttribute(sista::Attribute::BLINK);
            std::cout << "ARCHER";
            break;
        case EndReason::STARVED:
            std::cout << "You have starved because you ran out of meat";
            break;
        case EndReason::TOUCHDOWN:
            std::cout << "Some enemy reached the top right area";
            break;
        default:
            std::cout << "Something unexpected went wrong internally";
            break;
    }
    std::cout << std::flush;
}

void initializeGlobalsFromConstants() {
    dumbMoveDistribution = std::bernoulli_distribution(DUMB_MOVE_PROBABILITY);
    Mine::explosion = std::bernoulli_distribution(MINE_EXPLOSION_IN_FRAME_PROBABILITY);
    Mine::mineDamage = std::uniform_int_distribution<int>(MINE_MINIMUM_DAMAGE, MINE_MAXIMUM_DAMAGE);
    Wall::wearing = std::bernoulli_distribution(WALL_WEARING_PROBABILITY);
    Archer::moving = std::bernoulli_distribution(ARCHER_MOVING_PROBABILITY);
    Archer::shooting = std::bernoulli_distribution(ARCHER_SHOOTING_PROBABILITY);
    Archer::spawning = std::bernoulli_distribution(ARCHER_SPAWNING_PROBABILITY);
    Worm::turning = std::bernoulli_distribution(WORM_TURNING_PROBABILITY);
    Worm::moving = std::bernoulli_distribution(WORM_MOVING_PROBABILITY);
    Worm::spawning = std::bernoulli_distribution(WORM_SPAWNING_PROBABILITY);
    Worm::eatingTail = std::bernoulli_distribution(WORM_EATING_TAIL_PROBABILITY);
    Worm::eatingArcher = std::bernoulli_distribution(WORM_EATING_ARCHER_PROBABILITY);
    Worm::clayRelease = std::bernoulli_distribution(CLAY_RELEASE_PROBABILITY);
}

/** @brief Sets the local constants to the values passed as parameter
 * @param constants The constants to be set
 * @todo Add error handling around std::get<T> or maybe just go for std::holds_alternative<T>
 */
void setConstantsToReceivedValues(const std::map<std::string, std::variant<int, float>>& constants) {
    WIDTH = std::get<int>(constants.at("WIDTH"));
    HEIGHT = std::get<int>(constants.at("HEIGHT"));
    TUNNEL_UNIT = std::get<int>(constants.at("TUNNEL_UNIT"));
    PORTALS_PER_LINE = std::get<int>(constants.at("PORTALS_PER_LINE"));
    FRAME_DURATION = std::get<int>(constants.at("FRAME_DURATION"));
    BULLET_SPEED = std::get<int>(constants.at("BULLET_SPEED"));
    DROP_INVENTORY_ON_DEATH = std::get<int>(constants.at("DROP_INVENTORY_ON_DEATH"));
    INITIAL_CLAY = std::get<int>(constants.at("INITIAL_CLAY"));
    INITIAL_BULLETS = std::get<int>(constants.at("INITIAL_BULLETS"));
    INITIAL_MEAT = std::get<int>(constants.at("INITIAL_MEAT"));
    INITIAL_INVENTORY = {
        static_cast<short>(INITIAL_CLAY),
        static_cast<short>(INITIAL_BULLETS),
        static_cast<short>(INITIAL_MEAT)
    };
    LOOT_ARCHER_CLAY = std::get<int>(constants.at("LOOT_ARCHER_CLAY"));
    LOOT_ARCHER_BULLETS = std::get<int>(constants.at("LOOT_ARCHER_BULLETS"));
    LOOT_ARCHER_MEAT = std::get<int>(constants.at("LOOT_ARCHER_MEAT"));
    LOOT_WORM_HEAD_CLAY = std::get<int>(constants.at("LOOT_WORM_HEAD_CLAY"));
    LOOT_WORM_HEAD_BULLETS = std::get<int>(constants.at("LOOT_WORM_HEAD_BULLETS"));
    LOOT_WORM_HEAD_MEAT = std::get<int>(constants.at("LOOT_WORM_HEAD_MEAT"));
    COST_OF_MINE_CLAY = (short)std::get<int>(constants.at("COST_OF_MINE_CLAY"));
    COST_OF_MINE_BULLETS = (short)std::get<int>(constants.at("COST_OF_MINE_BULLETS"));
    COST_OF_MINE_MEAT = (short)std::get<int>(constants.at("COST_OF_MINE_MEAT"));
    MEAT_DURATION_PERIOD = std::get<int>(constants.at("MEAT_DURATION_PERIOD"));
    SPAWN_COORDINATES_Y = (unsigned short)std::get<int>(constants.at("SPAWN_COORDINATES_Y"));
    SPAWN_COORDINATES_X = (unsigned short)std::get<int>(constants.at("SPAWN_COORDINATES_X"));
    RESPAWN_COORDINATES_Y = (unsigned short)std::get<int>(constants.at("RESPAWN_COORDINATES_Y"));
    RESPAWN_COORDINATES_X = (unsigned short)std::get<int>(constants.at("RESPAWN_COORDINATES_X"));
    MINE_MINIMUM_DAMAGE = std::get<int>(constants.at("MINE_MINIMUM_DAMAGE"));
    MINE_MAXIMUM_DAMAGE = std::get<int>(constants.at("MINE_MAXIMUM_DAMAGE"));
    MINE_SENSITIVITY_RADIUS = std::get<int>(constants.at("MINE_SENSITIVITY_RADIUS"));
    MINE_DAMAGE_RADIUS = std::get<int>(constants.at("MINE_DAMAGE_RADIUS"));
    INITIAL_WALL_STRENGTH = std::get<int>(constants.at("INITIAL_WALL_STRENGTH"));
    WORM_HEALTH_POINTS = std::get<int>(constants.at("WORM_HEALTH_POINTS"));
    WALL_WEARING_PROBABILITY = std::get<float>(constants.at("WALL_WEARING_PROBABILITY"));
    DAMAGED_WALLS_COUNT = std::get<int>(constants.at("DAMAGED_WALLS_COUNT"));
    MINE_EXPLOSION_IN_FRAME_PROBABILITY = std::get<float>(constants.at("MINE_EXPLOSION_IN_FRAME_PROBABILITY"));
    DUMB_MOVE_PROBABILITY = std::get<float>(constants.at("DUMB_MOVE_PROBABILITY"));
    ARCHER_SPAWNING_PROBABILITY = std::get<float>(constants.at("ARCHER_SPAWNING_PROBABILITY"));
    ARCHER_MOVING_PROBABILITY = std::get<float>(constants.at("ARCHER_MOVING_PROBABILITY"));
    ARCHER_SHOOTING_PROBABILITY = std::get<float>(constants.at("ARCHER_SHOOTING_PROBABILITY"));
    WORM_TURNING_PROBABILITY = std::get<float>(constants.at("WORM_TURNING_PROBABILITY"));
    WORM_SPAWNING_PROBABILITY = std::get<float>(constants.at("WORM_SPAWNING_PROBABILITY"));
    WORM_EATING_ARCHER_PROBABILITY = std::get<float>(constants.at("WORM_EATING_ARCHER_PROBABILITY"));
    WORM_EATING_TAIL_PROBABILITY = std::get<float>(constants.at("WORM_EATING_TAIL_PROBABILITY"));
    WORM_MOVING_PROBABILITY = std::get<float>(constants.at("WORM_MOVING_PROBABILITY"));
    CLAY_RELEASE_PROBABILITY = std::get<float>(constants.at("CLAY_RELEASE_PROBABILITY"));
    INITIAL_ARCHERS = std::get<int>(constants.at("INITIAL_ARCHERS"));
    INITIAL_WORMS = std::get<int>(constants.at("INITIAL_WORMS"));
    WORM_LENGTH = std::get<int>(constants.at("WORM_LENGTH"));
    initializeGlobalsFromConstants();
}

void pickUpConstants() {
    WIDTH = cWIDTH;
    HEIGHT = cHEIGHT;
    TUNNEL_UNIT = cTUNNEL_UNIT;
    PORTALS_PER_LINE = cPORTALS_PER_LINE;
    FRAME_DURATION = cFRAME_DURATION;
    BULLET_SPEED = cBULLET_SPEED;
    DROP_INVENTORY_ON_DEATH = cDROP_INVENTORY_ON_DEATH;
    INITIAL_CLAY = cINITIAL_CLAY;
    INITIAL_BULLETS = cINITIAL_BULLETS;
    INITIAL_MEAT = cINITIAL_MEAT;
    INITIAL_INVENTORY = {
        static_cast<short>(INITIAL_CLAY),
        static_cast<short>(INITIAL_BULLETS),
        static_cast<short>(INITIAL_MEAT)
    };
    LOOT_ARCHER_CLAY = cLOOT_ARCHER_CLAY;
    LOOT_ARCHER_BULLETS = cLOOT_ARCHER_BULLETS;
    LOOT_ARCHER_MEAT = cLOOT_ARCHER_MEAT;
    LOOT_WORM_HEAD_CLAY = cLOOT_WORM_HEAD_CLAY;
    LOOT_WORM_HEAD_BULLETS = cLOOT_WORM_HEAD_BULLETS;
    LOOT_WORM_HEAD_MEAT = cLOOT_WORM_HEAD_MEAT;
    COST_OF_MINE_CLAY = cCOST_OF_MINE_CLAY;
    COST_OF_MINE_BULLETS = cCOST_OF_MINE_BULLETS;
    COST_OF_MINE_MEAT = cCOST_OF_MINE_MEAT;
    MEAT_DURATION_PERIOD = cMEAT_DURATION_PERIOD;
    SPAWN_COORDINATES_Y = cSPAWN_COORDINATES_Y;
    SPAWN_COORDINATES_X = cSPAWN_COORDINATES_X;
    RESPAWN_COORDINATES_Y = cRESPAWN_COORDINATES_Y;
    RESPAWN_COORDINATES_X = cRESPAWN_COORDINATES_X;
    MINE_MINIMUM_DAMAGE = cMINE_MINIMUM_DAMAGE;
    MINE_MAXIMUM_DAMAGE = cMINE_MAXIMUM_DAMAGE;
    MINE_SENSITIVITY_RADIUS = cMINE_SENSITIVITY_RADIUS;
    MINE_DAMAGE_RADIUS = cMINE_DAMAGE_RADIUS;
    MINE_EXPLOSION_IN_FRAME_PROBABILITY = cMINE_EXPLOSION_IN_FRAME_PROBABILITY;
    INITIAL_WALL_STRENGTH = cINITIAL_WALL_STRENGTH;
    WALL_WEARING_PROBABILITY = cWALL_WEARING_PROBABILITY;
    DAMAGED_WALLS_COUNT = cDAMAGED_WALLS_COUNT;
    WORM_HEALTH_POINTS = cWORM_HEALTH_POINTS;
    DUMB_MOVE_PROBABILITY = cDUMB_MOVE_PROBABILITY;
    ARCHER_SPAWNING_PROBABILITY = cARCHER_SPAWNING_PROBABILITY;
    ARCHER_MOVING_PROBABILITY = cARCHER_MOVING_PROBABILITY;
    ARCHER_SHOOTING_PROBABILITY = cARCHER_SHOOTING_PROBABILITY;
    WORM_TURNING_PROBABILITY = cWORM_TURNING_PROBABILITY;
    WORM_SPAWNING_PROBABILITY = cWORM_SPAWNING_PROBABILITY;
    WORM_EATING_ARCHER_PROBABILITY = cWORM_EATING_ARCHER_PROBABILITY;
    WORM_EATING_TAIL_PROBABILITY = cWORM_EATING_TAIL_PROBABILITY;
    WORM_MOVING_PROBABILITY = cWORM_MOVING_PROBABILITY;
    CLAY_RELEASE_PROBABILITY = cCLAY_RELEASE_PROBABILITY;
    INITIAL_ARCHERS = cINITIAL_ARCHERS;
    INITIAL_WORMS = cINITIAL_WORMS;
    WORM_LENGTH = cWORM_LENGTH;
    initializeGlobalsFromConstants();
}

/** @brief Places the client's player at the coordinates negotiated with the server
 * @param connectionToServer the connection over which to negotiate with the server
 * @note by default the respawnCoordinates of said Player will be set to the spawn ones
 */
void placeClientPlayer(std::shared_ptr<ClientInavjagaGSPIO> connectionToServer) {
    sista::Coordinates spawn = negotiateCoordinates(field, connectionToServer);
    Player::localPlayer = std::make_shared<Player>(spawn);
    Player::localPlayer->respawnCoordinates = spawn;
    Player::localPlayer->mode = Player::Mode::BULLET;
    field->addPawn(Player::localPlayer);
}

/** @brief Negotiates the spawn coordinates with the client
 * @param field_ The field on which to place the player of this client
 * @param client The connection to the client to negotiate with
 * @retval {SPAWN_COORDINATES_Y, SPAWN_COORDINATES_X} if no coordinates agreed upon
 * @return The spawn coordinates agreed upon with the client
 */
sista::Coordinates negotiateCoordinates(std::weak_ptr<sista::SwappableField> field_, std::shared_ptr<ServerInavjagaGSPIO> client) {
    sista::Coordinates candidate{SPAWN_COORDINATES_Y, SPAWN_COORDINATES_X};
    // The < condition is actually a >=, it's just that we are dealing with unsigned integers
    for (unsigned short y = TUNNEL_UNIT * 2 - 1; y < TUNNEL_UNIT * 2; y--) {
        for (unsigned short x = WIDTH - 1; x < WIDTH; x--) {
            candidate = {y, x};
            if (field_.lock()->isFree(candidate)) {
                #if DEBUG
                {
                    std::unique_lock lock(stderrMutex);
                    std::cerr << "Offering {" << y << ", " << x << "}" << std::endl;
                }
                #endif
                if (client->offerCoordinates(candidate)) {
                    return candidate;
                }
            }
        }
    }
    return candidate;
}

/** @brief Negotiates the clien'ts own spawn coordinates with the server
 * @param field_ The field on which to place the player of this client
 * @param server The connection to the server to negotiate with
 * @retval {SPAWN_COORDINATES_Y, SPAWN_COORDINATES_X} if no coordinates agreed upon
 * @return The spawn coordinates agreed upon with the server
 */
sista::Coordinates negotiateCoordinates(std::weak_ptr<sista::SwappableField> field_, std::shared_ptr<ClientInavjagaGSPIO> server) {
    sista::Coordinates candidate;
    while (true) {
        candidate = server->recvCoordinates();
        if (candidate.y >= TUNNEL_UNIT * 2 || field_.lock()->isOutOfBounds(candidate)) {
            server->sendNo();
        } else {
            server->sendYes();
            break;
        }
    }
    return candidate;
}

/** @brief Enters offline mode
 * @details Empties the buffer of moves received from a remote source
 * @note Called by the game thread after the remote input thread stops.
 */
void enterOfflineMode() {
    std::unique_lock lock(movesBufferMutex);
    std::priority_queue<MoveEvent> localMoves;
    while (!movesBuffer.empty()) {
        MoveEvent move = movesBuffer.top();
        movesBuffer.pop();
        if (move.playerId == Player::localPlayerId) localMoves.push(move);
    }
    movesBuffer.swap(localMoves);
    for (size_t i = 0; i < Player::players.size(); ++i) {
        if (i == Player::localPlayerId || !Player::players[i]) continue;
        Player::players[i]->remove();
        Player::players[i].reset();
    }
}

void deallocateAll() {
    Archer::archers.clear();
    Bullet::bullets.clear();
    Chest::chests.clear();
    EnemyBullet::enemyBullets.clear();
    Player::players.clear();
    Portal::portals.clear();
    Mine::mines.clear();
    Wall::walls.clear();
    Worm::worms.clear();
    WormBody::wormBodies.clear();
}

std::unordered_map<Direction, sista::Coordinates> directionMap = {
    {Direction::UP, {(unsigned short)-1, 0}},
    {Direction::RIGHT, {0, 1}},
    {Direction::DOWN, {1, 0}},
    {Direction::LEFT, {0, (unsigned short)-1}}
};
std::unordered_map<Direction, char> directionSymbol = {
    {Direction::UP, '^'},
    {Direction::RIGHT, '>'},
    {Direction::DOWN, 'v'},
    {Direction::LEFT, '<'}
};
std::set<char> movementKeys = {
    'w', 'W', 'd', 'D', 's', 'S', 'a', 'A'
};
std::random_device randomDevice;
std::minstd_rand rng;
std::map<int, std::vector<int>> passages; // Lateral passages, "main tunnel" tresholds
std::map<int, std::vector<int>> breaches; // Central breaches, "holes"
