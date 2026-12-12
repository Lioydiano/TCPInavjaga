# TCPInavjaga

A TCP client/server version of [Inävjaga](https://github.com/FLAK-ZOSO/Inavjaga), a C++ terminal game based on [Sista](https://github.com/FLAK-ZOSO/Sista).

![banner](image/banner.png)

## Build

Requires a C++17 compiler, GNU Make, and Sista. On systems with Sista installed:

```bash
make
make SERVER=1
```

To build with a local copy of Sista (vendored into `include/sista`):

```bash
make USE_LOCAL_SISTA=1
make SERVER=1 USE_LOCAL_SISTA=1
```

The client build creates `inavjaga`; the server build creates `inavjagaServer`.

## Run

Both programs take...

- the server address
- moves port
- synchronization port

```bash
# Player 1
./inavjagaServer 203.0.113.42 9999 9998 2>server.log

# Player 2
./inavjaga 203.0.113.42 9999 9998 2>client.log

# Player 3
./inavjaga 203.0.113.42 9999 9998 2>client.log
```

Use the same address and ports for each client.

```bash
# Player 1
./inavjagaServer 127.0.0.1 9999 9998 2>server.log

# Player 2
./inavjaga 127.0.0.1 9999 9998 2>client.log
```
*A localhost example just in case*

## Description

### Purpose

Your character is represented by the `$` symbol and is surviving day by day hunting for food and protecting its home from the dangers of the tunnels.

![Home area](image/home.png)

If the enemies will reach home, no hopes will be left, so you need to defend it at all costs.

### Worms

The tunnels are haunted by worms such as the one represented below.

```bash
>>>>
   v
   v>H
```

Vulnerable to headshots, worms leave behind clay that can be used to craft mines.

### Archers

The archers are smart enemies who know well the tunnels and can move through the breaches in the walls.

```bash
A
```

They can shoot you from a distance, so you need to be careful when they are around. If you manage to kill them, you can harvest their arrows.

### Resources

The game features various resources that you can collect:

- **Clay**: can be used to craft mines; it is left behind by worms;
- **Bullets**: can be fired; as such both archers' arrows and worms' scales can be used as bullets;
- **Meat**: is eaten to avoid starving; it is dropped by worms and archers;

### Portals

The game features portals that can be used exclusively by the player to travel between different areas of the tunnels.

```bash
&
```

## Instructions

### Controls

The controls for motion are:
- `W`, `A`, `S`, `D`: move the character; both uppercase and lowercase letters work;

The controls for executing actions are:
- `I`, `J`, `K`, `L`: interact with the world; both uppercase and lowercase letters work;

The controls for switching modes are:
- `c`: switch to the ***collect*** mode; both uppercase and lowercase letters work;
- `b`: switch to the *shoot **bullet*** mode; both uppercase and lowercase letters work;
- `m`: switch to the *build **mine*** mode; both uppercase and lowercase letters work;
- `e`: switch to the *dump **chest*** mode; both uppercase and lowercase letters work; lowercase `q` works too;

The controls for game actions are:
- `Q`: quit the game; only uppercase letter works;
- `p`: pause the game and force reprint of the screen; both uppercase and lowercase letters work; `.` works too;
- `+`, `-`: speed up/down the game by a factor of 4; both `+` and `-` work;
