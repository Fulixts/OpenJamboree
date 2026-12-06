# Online play over the network: how it is built

This is the reference for the online/LAN infrastructure of OpenJamboree: what runs where, the files, the settings,
and how to test it. Design notes and the investigation log are in `docs/ONLINE_SPEC.md` (sections 2-5); this file is
the map of what exists in the code. Keep it current when the network code changes.

## The idea in one paragraph

Super Mario Party Jamboree has no local wireless mode; its multiplayer is the online mode, which talks to Nintendo's
NPLN servers (gRPC over HTTP/2 over TLS). OpenJamboree replaces those servers with a small server built into the
runtime of **one player's game (the host)**. The other players' games are pointed at the host's address (over a LAN
or a ZeroTier network). There is no dedicated server and nothing runs outside the players' PCs. After the servers have
grouped the players, the game's own peer-to-peer layer (Pia) connects them directly.

```
 friend's PC                                   host's PC (online_host empty)
 ┌──────────────────────────┐                  ┌───────────────────────────────────────────────┐
 │ game ── bsd/sfdnsres HLE │  TCP 443→47443   │ game ── bsd/sfdnsres HLE                      │
 │   *.nintendo.net → host  ├─────────────────▶│ built-in server (runtime/online.c + npln.c):  │
 │                          │  UDP 10025/10125 │  TLS (mbedTLS) + HTTP/2 (nghttp2) + gRPC      │
 │                          ├─────────────────▶│  Auth, Ugcstore, GameSessionService,          │
 │                          │  UDP 3478 (STUN) │  Matchmaker, Gamesync; NAT check; STUN        │
 │                          │◀────────────────▶│                                               │
 │        Pia (P2P) ◀───────┼──── direct UDP ──┼──▶ Pia (P2P)                                  │
 └──────────────────────────┘                  └───────────────────────────────────────────────┘
```

## Where things live

| File | What it does |
|---|---|
| `runtime/lan.c` | Sockets for the game (the Horizon `bsd` service on Winsock/BSD), `sfdnsres` DNS (every `*.nintendo.net`/`.com` name resolves to the host), port 443 → `online_port` redirect for the host's address, adapter choice (`lan_interface`), the old LDN local-wireless layer (`lan_peers`). |
| `runtime/svc_core.c` | Other services the online mode needs: `nifm` (network is up, profile, IP), `acc` (per-PC network service account id and id token JWT), `nsd` (environment `lp1`), `ntc`, `ssl` (hands our CA to the game as the built-in certificates), `ectx`. `online=1` turns the online mode on and starts the server. |
| `runtime/online.c` | The server transport: TCP listener on `online_port`, TLS with `<exe>_online/leaf.pem`+`leaf.key` (ALPN h2), HTTP/2 sessions, gRPC framing. Unary calls, server streams (Track*Ticket) and the bidirectional `KeepUserSession` stream. Also Pia's NAT check responder (UDP 10025/10125) and a STUN responder (UDP `online_stun_port`). Starts only on the host. |
| `runtime/npln.c` | The NPLN services themselves, a small protobuf codec and the in-memory state: users and tokens (Auth), saved documents (Ugcstore), rooms and matchmaking (GameSessionService, Matchmaker), the Gamesync document store and its watches. |
| `runtime/online_stub.c` | Used instead of `online.c`/`npln.c` when the network libraries are not built. |
| `tools/build_net_libs.py` | Builds mbedTLS 3.6.8 and nghttp2 1.71 as static libraries into `runtime/{mbedtls,nghttp2}/{win,lin}/` (not committed). `setup.py` calls it. |
| `nxloader.py` (`BUILTIN_PATCHES`) | Patches to the 2.3.0 `main` applied at recompile time (see below). |
| `_work/online_probe.ps1` | Drives one copy of the game from the title screen to the online mode in background mode (reads the screen from F7 shots). `-Continue` keeps pressing A into matchmaking. |
| `_work/online_pair.ps1` | Runs two copies at once (host here, guest in another folder) for two-player tests on one PC. |

## Flow, as the game does it

1. **Account and environment**: `acc` gives a per-PC account id and an id token (JWT, `sub` = account id); `nsd` says
   `lp1`; `nifm` says the network is up.
2. **Auth** (`nn.npln.auth.v1.Auth`): `CreateUser`/`IssueToken`/`IssuePrearrangedUserToken`. Access tokens are
   ES256-shaped JWTs with `sub` (user id) and `npln.tid`; the server reads the caller back from `sub` in the
   `authorization` header (requests themselves only say `users/current`).
3. **Ugcstore**: `GetDocument`/`CommitDocuments` for the player's saved online data (kept in memory).
4. **Matchmaking**: the game opens its own room (`CreateGameSessionCreationTicket`, config `BqP1`, with room
   properties) and then searches (`CreateMatchmakingTicket`, config `BqP4`). The host groups searchers into the room
   of whoever searched first and copies the search's attributes (`gameMode`) into the room. Tickets are followed with
   gRPC server streams (`Track*Ticket`). Settings: `online_match_size`, `online_search_wait`, `online_match_gather`.
5. **Gamesync** (`nn.npln.gamesync.v1.Gamesync`): each player calls `IssueToken` (`user_session`,
   `matchmaking_id_token`) and opens `KeepUserSession`, a bidirectional stream on which it *watches* targets
   (document lists or collections). The host keeps one document store per room, creates the system documents
   `docs/__us/<nn>` (one per player: `uid`, `ussid`, `ucsid`, `st`, `att`, `ltc`, `tn`), answers each watch with
   `TargetChange` updated → `DocumentChange` exist per document → `TargetChange` listed (the responses' `target_id`
   is the last part of the target name, e.g. `1`), and pushes every later write to whoever watches it. Players write
   their own documents (`docs/__pgn/All/__pus/<nn>`, `docs/__mt/nat_traversal`, ...) through `WriteDocuments`.
   **Plaza groups** (Partida online at the plaza PC): Criar grupo opens a room with config `BqP4` the same way;
   Entrar em um grupo calls `friends.v1.Friends` (`ActivateUser`, `SubscribeFriendUsers`), the console's
   `nn::friends` `GetFriendListIds` (the runtime asks the host over UDP 3478, `OJFRIEND`), `QueryGameSessions`
   (friends' open groups; integer search values are bit masks) and `CreateGameSessionShortAlias` per group, and
   "Sim" calls `GetGameSessionShortAlias` (`.../GameSessionShortAliases/<room id>`) then `JoinGameSession`. Each
   `UserSession` must carry the player's attributes (`_Bex_PlayerNames`, ...) or the list stays grey (bug 40).
   `docs/__gs/s` must publish `ip` (is public) as 1 or the joiner leaves at once, and the owner's write to
   `docs/__gs/m` when the party starts (`cp`/`ip` false) is merged into `docs/__gs/s`, or everyone freezes after
   "Open End".
6. **ICE / STUN**: `AllocateIceServerSet` returns a STUN server on the host (`online_stun_port`, 3478 by default).
7. **Pia**: the game's P2P layer then connects the players directly, using what was exchanged through Gamesync.

## Certificates

The game only talks TLS to servers signed by a CA it trusts. The runtime's `ssl` service gives the game our CA
(`<exe>_online/ca.der`) as Nintendo's built-in certificates, and the host's server presents
`<exe>_online/leaf.pem`/`leaf.key`, signed by that CA. These files are local and must never be committed.

The leaf certificate's subjectAltName must cover every name the game connects to. gRPC checks the call's
`:authority` against the certificate before it sends anything (a mismatch fails the call inside the game as
UNAUTHENTICATED/UNAVAILABLE with no traffic). Names seen so far:

- `t-adf89f68-lp1.lp1.t.npln.srv.nintendo.net` (Auth, matchmaking, Gamesync channel target)
- `gamesync.npln.nintendo.net` (`:authority` of the Gamesync calls)
- wildcards in use: `*.npln.srv.nintendo.net`, `*.lp1.t.npln.srv.nintendo.net`, `*.lp1.npln.srv.nintendo.net`,
  `*.srv.nintendo.net`, `*.nintendo.net`, `*.lp1.p.srv.nintendo.net`, `*.p.srv.nintendo.net`, `*.npln.nintendo.net`

A wildcard covers one label only (`*.nintendo.net` does not cover `gamesync.npln.nintendo.net`).

**Made automatically, the same on every build** (`online_certs_ensure` in `runtime/online.c`, run when the online
mode starts): an RSA-2048 CA and a server certificate with the names above, generated with Mbed TLS from a fixed
public seed, written to `<exe>_online/` (`ca.der`, `leaf.pem`, `leaf.key`, stamp `gen1`). Two builds make
byte-identical files, so nothing goes from the host to the friends; that holds across systems too (checked
2026-12-03: the same code on Linux with GCC 15.2 and on Windows with GCC 16.2 made the same `ca.der`, SHA-256
`af66c2d4...`). Older hand-made files are replaced once (no
`gen1` stamp). Builds without the TLS library (`online_stub.c`) cannot make them.

Risk, accepted by the owner (2026-11-29): the CA key is the same for everyone who builds OpenJamboree, so anyone on
your ZeroTier network with a build could pose as the host. The trust only exists inside the game's online mode (the
runtime gives this CA to the game; the OS never trusts it). A per-host CA would need the friends to fetch it from the
host first.

## Patches to the game (`nxloader.py`, 2.3.0 `main`, build id `D70CE172...`)

| Offset | Change | Why |
|---|---|---|
| `0xACA000` | `cbz w0` → `nop` | gRPC `ssl_check_peer`: the peer-name branch to "Peer name ... is not in peer certificate" never fails. Added while the certificate lacked `gamesync.npln.nintendo.net`; may no longer be needed now that the certificate covers it. |
| `0xACBF64` | `cbz x0` → `b` | gRPC client auth filter: skip the call-credentials security-level check. Added during the same investigation; also possibly unnecessary now. |

Both are applied when the game is recompiled (`switchrecomp.py <game> -o ...`), so every player gets them.
Remove one only after a two-player test passes without it.

## Settings (`SuperMarioPartyJamboree.ini`)

| Key | Default | Meaning |
|---|---|---|
| `online` | `0` | `1` = the online mode is available (and this PC hosts if `online_host` is empty). |
| `online_host` | empty | The host's address (its ZeroTier/LAN IP). Empty on the host itself. `auto`: the game that announces it hosts in the lobby, with the port it announces; if none does, the auto games vote and the lowest lobby id hosts (Esc menu "Automatic", Recomp Launcher "Automatic (join whoever hosts, or host)"). |
| `online_port` | `47443` | TCP port of the built-in server (the game's 443 is redirected to it). |
| `online_stun_port` | `3478` | UDP port of the STUN responder. |
| `online_user` | a random id kept in `<exe>_online/user` | Picks this game's account id. Each install makes its own the first time it goes online (bug 29: the computer's name made two Steam Decks one player). |
| `nickname` | `Player` | The name other players see (the account profile's nickname, up to 31 bytes). |
| `online_delay` | `60` | Seconds before nifm reports internet requests as accepted (`0` in tests). |
| `online_match_size` | `4` | Players per room. |
| `online_search_wait` | `120` | Seconds a lone search waits for a second player. Set this on the host. An existing override still applies. |
| `online_match_gather` | `3` | Seconds to wait for more searchers once two are searching. |
| `online_gamesync_host` | `t-adf89f68-lp1.lp1.t.npln.srv.nintendo.net` | Host name the room gives for Gamesync (it resolves to the host). |
| `online_short_alias` | `0` | `0` answers CreateGameSessionShortAlias as UNIMPLEMENTED (the game then goes on to the P2P setup, see problem 14); `1` answers it and the players stop before Pia. Plaza groups (`BqP4`) always get one: their list needs it. |
| `online_relay_addr`, `online_relay_port` | empty, `0` | Pia relay server given in `docs/__gs/f` (none: players connect directly). |
| `online_tls_debug` | `0` | mbedTLS debug level for the server. |
| `lan_interface` | auto | The network adapter/IP to use. Auto: the adapter whose subnet holds `online_host` or a `lan_peers` address (any kind, Tailscale/WireGuard included), then ZeroTier, Radmin VPN, Hamachi, then the one with the default route. |
| `lan_peers` | empty | Friends' IPs (comma separated) that also get every broadcast as unicast. Only needed on networks without broadcast (Tailscale, WireGuard); there one side is enough, the other learns it from the first packet. |

## Network ports to open on the host (Windows firewall)

- TCP `online_port` (47443): the built-in server.
- UDP 10025 and 10125: Pia's NAT check.
- UDP `online_stun_port` (3478): STUN.
- UDP 47450 (every player): the lobby announcements.
- The UDP ports Pia uses between players (to be confirmed once players connect).

The game checks the firewall itself when online starts (bug 28): the log says `online: the Windows firewall lets this
game receive on public networks` or `... blocks this game ...`, and the Network tab shows it to the host with a button,
"Allow the game in the firewall", that asks Windows for permission and replaces this program's inbound rules with one
that allows every network type. Only rules for this program are read, not rules for every program or for ports.

## Two PCs over ZeroTier

1. Both PCs join the same ZeroTier network; note the host's ZeroTier IP.
2. Host: `online=1`, `online_host=` (empty). Friend: `online=1`, `online_host=<host ZeroTier IP>`.
   On Windows and Linux the Esc menu's **Network** tab sets these (online on/off, "Who hosts": Automatic / I host / Join by IP
   with the host's IP, the adapter, the nickname). Its **Players on the network** list shows every game with online=1 on the
   network (the lobby: each game broadcasts its nickname and whether it hosts every 2 s on UDP 47450); "Join <nick>" next
   to a host sets `online_host` to it. Choosing "I host" with the game open starts the server at once. macOS has
   no menu yet: edit the .ini there (the game still announces itself in the lobby).
3. Both: `lan_interface=<own ZeroTier IP>` if the PC has more than one adapter; `nickname=<name>` (default
   `Player`) is the name the other players see.
4. Certificates: none to copy. Every build makes the same ones (see Certificates).
5. Firewall: every player's game receives Pia traffic directly on a random UDP port, so allow the game program
   itself, not ports. Windows marks the ZeroTier network as Public: allow it on Public networks (or mark the
   network Private). On Linux nothing is needed unless a firewall (ufw/firewalld) is on; then allow the ZeroTier
   interface.
6. In the game: Mario Party > Todo o mundo on both PCs within the host's `online_search_wait` (120 s).

Joining without typing the IP: `online_host=auto` (Esc menu "Automatic", Recomp Launcher "Online play >
Automatic") joins the game that announces it hosts in the lobby, and if nobody hosts the `auto` games choose one: the
lobby hello's byte 12 is 1 (hosts) or 0, and the byte after the nickname's 0 is 1 for an undecided auto game (older
builds stop reading at the nickname, so they never take an undecided game for a host); 3 s after its lobby starts an undecided game
with the lowest id among the undecided ones hosts and starts the server, and keeps hosting until it closes; on macOS, which has no Esc menu,
this or the launcher setting is the way in. A joining game checks once, when online starts, that the host's
server answers (TCP connect to its port, 3 s): `online: the host's server at <ip>:<port> answers`, or `no answer ...`
(the host's game isn't hosting, or its firewall drops the network). The Network tab shows it, and "Test the connection to
the host" checks again. The host logs each check as one connection that closes before TLS.

Verified on one PC with two copies on the ZeroTier IP (2026-11-28): two 25-minute runs with `_work/mash.ps1`
playing both copies went through several rounds and minigames without a disconnect. Once the game showed
"A conexão está instável" for a moment and went on. Not yet tried between two real PCs, and the online mode has
never run on Linux (the Linux runtime builds in CI; a Linux PC joining as a guest needs no network libraries).

## Which virtual LAN (no server of ours anywhere)

Anything that puts the PCs on one IP network works; the game's traffic goes straight between the PCs.

| App | Broadcast | What to set | Note |
|---|---|---|---|
| Home network (same router) | yes | nothing | |
| ZeroTier | yes | nothing | Windows marks it Public: allow the game there. macOS names it `feth*`. |
| Radmin VPN | yes | nothing | 26.x addresses. |
| Hamachi | yes (mesh network) | nothing | 25.x addresses; a hub-and-spoke network only links spokes to the hub. |
| Tailscale | **no** | one friend's IP in `lan_peers` on either side | 100.64/10, /32 mask; the runtime widens it and sends broadcasts as unicast. |
| WireGuard | **no** | as Tailscale | |

The apps themselves need their own coordination servers (ZeroTier's roots, Hamachi/Radmin/Tailscale login) to set
the network up; that is outside the game. The home network needs none. The game looks up no name outside the host:
Nintendo names resolve to `online_host`, numeric addresses are used as is, any other name is refused and logged
(`online: dns ... refused`).

## Testing on one PC

`powershell -File _work/online_pair.ps1 -Second <folder of a second copy>` runs the host here and a second copy
(with `online_host=127.0.0.1`, `online_user=amigo`, `lan_interface=127.0.0.2` and `ca.der` in its `_online` folder),
both in background mode (`-Show` keeps background mode but places both windows side by side on the secondary
monitor, never focused, through `SWR_SHOW_AT=x,y[,w,h]`; `-Foreground` for normal windows), and prints the server's matchmaking lines. The probe
stops pressing keys once the search starts and closes both games as soon as bex leaves the session, so a failed
online attempt never turns into a local game. For a realistic run put both copies on a real address (the ZeroTier
IP) with `lan_peers=` empty; 127.x addresses make Pia drop its address candidates (problem 18). Leave
`online_search_wait` out of both test .ini files (or above the launch delay): with an old `online_search_wait=10` the
host's search ended before the second copy searched, and they never met. The second copy must start about 10 s after
the first; started closer, it can freeze on the loading screen.

## Debug switches (environment variables, off unless set)

| Variable | Shows |
|---|---|
| `SWR_ONLINE_FRAMES=1` | every HTTP/2 frame the server receives and sends |
| `SWR_ONLINE_BT=1` | the game's call stack when it shuts down a connection to the server |
| `SWR_TRACE_DYN=lo-hi,clo-chi` (+ `_MAX`, `_CHANGES`) | calls through the dispatch table into `[lo,hi)` from `[clo,chi)` |
| `SWR_TRACE_DYN_STR=1` + `SWR_POKE_LOGLEVEL=9a8c7e0,3` with `SWR_TRACE_DYN=a8061e0-a8061e4,8100000-8600000` | the game's own bex log (`[bex] ...` lines) |
| `SWR_BEX_BT=text` | stack, registers and the join status when a bex message containing `text` is logged |
| `SWR_BEX_BT_SKIP=n` | with `SWR_BEX_BT`, ignore the first `n` matching messages (e.g. the listener set at boot) |
| `SWR_DUMP_GRPC=1` with `SWR_TRACE_DYN=8a43310-8a43314,8006000-b000000` | every gRPC batch the game starts (metadata), and the status text of recent calls when a connection to the server closes |
| `SWR_VTSLOT=got,off` | the target of a vtable slot once the object exists |
| `SWR_ONLINE_UDP=1` | where each UDP packet the game sends goes, and its first bytes |
| `SWR_SHOW_AT=x,y[,w,h]` | not a log: with `SWR_BACKGROUND=1`, shows the test window at that spot instead of off-screen (still unfocused, muted, keyboard and pad ignored) |

Useful addresses (2.3.0): `0x8a43310` `CoreCodegen::grpc_call_start_batch`; `0x8142924`
`bex::NetworkModule::GetResultNplnSessionRpc` (gRPC-style status of the last session operation);
`0x81428e0` `GetResultJoinSelectedSession`.

## Problems found and the fixes applied

In the order they were hit. Each one stopped the online mode at some step; the symptom is what was visible from
outside, the cause what the investigation found.

| # | Symptom | Cause | Fix |
|---|---|---|---|
| 1 | The `npln-tenant-id` header arrived as `t-adf89f68-\x10`. | `nsd` GetEnvironmentIdentifier wrote the environment into the raw reply instead of the output buffer. | `svc_core.c`: `lp1` goes to the output buffer. |
| 2 | TLS closed before the ClientHello. | gRPC sends with `SendMMsg`, which `bsd` did not implement. | `lan.c`: `SendMMsg`/`RecvMMsg` with the serialized `mmsghdr` layout. |
| 3 | After Pia's NAT check the game aborted (`svcBreak`, NetworkModule). | A non-blocking `RecvFrom` with no data returned errno 22 instead of 11: switching the socket back to blocking (`ioctlsocket`) reset `WSAGetLastError` before it was read. | `lan.c`: `restore_block` keeps the last socket error. |
| 4 | Matchmaking calls were UNIMPLEMENTED; the game looped. | No matchmaking service. | `npln.c`: GameSessionService + Matchmaker, rooms and grouping; `online.c`: gRPC server streams for `Track*Ticket`. |
| 5 | Two PCs were the same player for the server. | The `acc` id token was a fixed JWT, and requests only say `users/current`. | Per-PC account id (`online_user` or the computer name); the server takes the caller from the token. |
| 6 | Grouped players went back to searching about 1 s later; `GetResultNplnSessionRpc` = 9. | The SDK reads its own user from the access token and looks for itself in the match; the plain-string token (and `users/current` in the returned user definitions) hid it. | Access tokens are JWTs with `sub`/`npln.tid`; the returned user definitions name the real user. (The 96-byte header buffer first cut the long tokens off: raised to 2048.) |
| 7 | The room was refused right after the match. | The room the game opens carries properties (`_Bex_PropIsHost`, `gameMode`...) that the server did not return, and grouping made a new empty room. | Rooms keep their properties; searchers join the room of whoever searched first; the search's `gameMode` is copied into the room. |
| 8 | After the match a TLS connection opened and closed with no request; the join ended with status 14 (UNAVAILABLE). | Found by reading gRPC's own status text from the game's memory: "Invalid host gamesync.npln.nintendo.net set in :authority metadata." The Gamesync calls use that name and the certificate did not cover it. | Certificate: added `gamesync.npln.nintendo.net` and `*.npln.nintendo.net`. (Two game patches added while chasing this, see the table above, may now be unnecessary.) |
| 9 | Gamesync `KeepUserSession` opened but nothing could be answered. | The server only handled a request once the client ended its stream. | `online.c`: bidirectional streams; each gRPC message is handed over as its DATA arrives. |
| 10 | The game watched `docs/__us/<nn>` and waited forever. | Those are server-owned user session documents that did not exist. | `npln.c`: Gamesync document store; the room creates one `__us` document per player and answers the watch. |
| 11 | The documents went out but the game still waited. | Responses carried the full target name in `target_id`; the game matches on the short id (`1`). | `target_id` = last part of the target name; `TargetChange` updated → documents → listed. |
| 12 | The game asked for `AllocateIceServerSet` and `CreateGameSessionShortAlias` (UNIMPLEMENTED), then gave up; field transforms were ignored. | Missing services. | ICE set with a STUN and a TURN entry on the host (`online.c` STUN responder), short aliases, transforms (request time, increment/max/min). |
| 13 | Both players waited on `docs/__gs/s` and read `docs/__gs/f`, which did not exist. | Server-owned room documents. Field types read from the game's getters: `__gs/s` = `cp` bool, `ip` bool, `pw` string, `ebf` bool, `bfmin` int, `bfmax` int, `prp` map; `__gs/f` = `gsid`, `addr`, `mcn` strings, `p`, `maxu` ints, `rs` list. | The room creates both (`gs_room_docs`). bex then logs `GameSessionMutableData(exists: 1, ...)`. |
| 14 | With the room code answered, both players stopped after "Update SessionProperties" and Pia never started. | Unknown; with `CreateGameSessionShortAlias` UNIMPLEMENTED the game goes on to the P2P setup. | `online_short_alias=0` (default in tests) answers UNIMPLEMENTED. The real meaning of the alias step is still open. |
| 15 | Each player's `upcsid` stayed 0; nobody led the P2P group. | The field `` `upcsid` `` (backticked path) is filled by transforms on a room counter: load global `__upcsidn`, max 20000, +1, store. | Room globals for `load/store/clear_global_value`; backticks stripped from field paths. Players now get 20001, 20002. |
| 16 | The game resolved an empty host name and Windows answered with another adapter's address. | `getaddrinfo(NULL, port)`: the game asking for its own address. | `lan.c`: an empty name resolves to the game's adapter (`lan_interface`). |
| 17 | UDP packets (Pia header `32 ab 98 64`) went to `127.0.0.1:34343`, where nothing listens. | Pia's monitoring server (`MonitoringServerAddressResolveJob`, port 34343): telemetry, not the game traffic. | Nothing to do (harmless). |
| 18 | Both players reach "Join End" and "2 participants", but each sees only its own Pia station; after 30 s "No station to send to" and they leave. Player 01 keeps writing its join request into `docs/__pgn/All/__stu/00` (the mailbox of player 00), and 00 never answers. | The request (`pl`, 559 bytes) carries **no address**: an empty candidate list. The one-PC test used 127.0.0.1/127.0.0.2, and Pia drops loopback addresses as candidates. With the ZeroTier address the game sent its first STUN Binding to the host. | Test on a real address (both copies on the ZeroTier IP, `lan_peers=` empty: an old `lan_peers=127.x` forces loopback mode). **Verified 2026-11-28**: with both copies on the ZeroTier IP the players exchange Pia packets (each copy binds its own UDP port, e.g. 65053 and 65178) and both games enter the same online board (round 1/15, two humans + two CPUs, the same scene on both screens). |
| 19 | Now and then, minutes into a party, one player gets `StationLeft` for both stations at once and leaves (once 13 s after the match, once at ~6 min; two 25-minute runs had none). | Open. Both times the other copy was on a long load (white screen, `Send Pause 11`), with two games and the masher sharing one PC: most likely its Pia stopped answering for a few seconds and the peer timed out. | None yet. Check on two real PCs before digging further. |
| 20 | Entrar em um grupo found nothing, then grey slots, then the host aborted on its own group's short alias; "Sim" got NOT_FOUND. | No Friends service, an empty console friend list, `gameMode` matched as a value (it is a mask), the alias collection spelled `gameSessionShortAliases` (the game parses `GameSessionShortAliases`) and numbered differently from the room id the joiner asks for, and `UserSession` without attributes. | Friends + `GetFriendListIds` over UDP 3478, `QueryGameSessions`/`JoinGameSession`/`BatchGetGameSessions`, aliases named after the room id, attributes from each `UserDefinition` (bug 40). |
| 21 | After a plaza group join both games see each other's station (2/4), then 0.5 s after `Join End` the guest leaves by itself. | `menu00::JoinSessionFiber` leaves silently because `IsSessionEntry()` is false: it needs both `cp` and `ip` (is public) in `docs/__gs/s`, and the host published `ip` as 0. | Fixed: `ip` published as 1 (`docs/JAMBOREE_PORT.md` bug 40). |
| 22 | After two games connected at the same moment, the host's server failed every later TLS handshake ("RSA - The private key operation failed") and "Partida online" did nothing. | One RSA key and one DRBG shared by all connection threads, mbedtls built without threading: concurrent handshakes corrupted the key. | Fixed: one handshake at a time (10 s receive timeout) and a locked DRBG in `online.c` (bug 40). |

Open next: (a) the two-copy run on the ZeroTier address, then a two-PC run; (b) if Pia then asks the TURN entry for a relay (`AttachMeshJob::WaitSetupRelayAddress`), a TURN server or removing the TURN entry; (c) whether the 120 s `online_search_wait` default and the short alias need changing for real play.

How the hidden causes were found (tools kept in the runtime, see "Debug switches"): the game's call stack when it
closes a connection, the game's own internal log (bex), the result codes of `bex::NetworkModule`, and the status
text gRPC writes for a failed call. They turn "the game silently gives up" into a message.

## Status

See `docs/ONLINE_SPEC.md` section 5 for what works and where it stops.
