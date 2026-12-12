# Nextendo Network: what an OpenJamboree client would need

**Research only.** Nextendo is not a selectable provider in OpenJamboree. To play with friends today, use the [private LAN/VPN mode](../README.md#playing-online-with-friends). Putting `nextendo.network` in **Join by IP** will not connect the two. This note records the evidence and a proposed path for [issue #29](https://github.com/Fulixts/OpenJamboree/issues/29); it does not resolve the request.

## What is known

| Evidence | What it establishes |
| --- | --- |
| Nextendo's [game compatibility list](https://wiki.nextendo.network/games) | For **Super Mario Party Jamboree, Switch version 2.3.0**, Nextendo lists matchmaking and friend rooms as supported; presence is marked untested. This describes their service, not this fork. The fork's [setup instructions](../README.md#setup) also target update 2.3.0. |
| Nextendo's [developer guide](https://wiki.nextendo.network/developers) and [app registration portal](https://nextendo.network/developers) | A desktop client has its own public client ID. The player authorizes the application in the browser. Nextendo supplies a game credential and network configuration. A room host's IP or a second copy of one player's login is not a substitute. |
| [Jamboree protocol notes](ONLINE_SPEC.md) and [current LAN implementation notes](../.agents/docs/online-network.md) | The title uses **NPLN** for account/session services (gRPC over HTTP/2 and TLS) and **Pia** for peer traffic. A NEX/PRUDP server is not the implementation target. Finding a room is not proof that two players can exchange game traffic. |

### Why this is not a DNS setting

The following are properties of the fork at [`88f43b3`](https://github.com/Fulixts/OpenJamboree/commit/88f43b3233334def4bbc8f0fc9aa5cf32e485b29):

- [`runtime/lan.c`](../runtime/lan.c): `online_host_ip` selects this PC, an automatically elected host, or a numeric IPv4 address. The guest resolver and port mapping send supported service names to the private host, not to a public matchmaking provider.
- [`runtime/svc_core.c`](../runtime/svc_core.c): `online_id_token` supplies a local identity and `ssl_certs` supplies LAN trust. [`online.c`](../runtime/online.c) and [`npln.c`](../runtime/npln.c) host the private lobby and room state. None of these is a Nextendo sign-in.
- The [LAN build adaptations](../nxloader.py) change assumptions about GameSync peer identity and channel credentials. A public provider needs normal certificate-chain **and hostname** verification end to end, including in the game's embedded TLS client. A separate trust store alone does not prove that verification runs.

## Proposed implementation, in order

1. **Isolate the provider.** Keep Offline and existing LAN behavior unchanged. An explicit Nextendo mode must not start the private room server, use LAN identities or trust, or fall back silently when sign-in fails. First demonstrate that an external-mode build has the original TLS checks (or equivalent verified enforcement) even if a LAN-built game is already cached. No credentials should leave the client before this gate passes.
2. **Give each player their own session.** Register OpenJamboree as a public desktop app, not under another emulator's ID. Use the system browser and authorization-code flow with PKCE S256, a random single-use `state`, and a short-lived loopback callback bound only to loopback. Start with `game.matchmaking`; justify any additional scope separately. No client secret or password in the launcher. Keep refresh credentials in the OS credential store; support sign-out/revocation, cancellation and expiry. See [native-app OAuth](https://www.rfc-editor.org/rfc/rfc8252) and [PKCE](https://www.rfc-editor.org/rfc/rfc7636).
3. **Separate account and game credentials.** Use OAuth only with the provider's HTTPS account API. The game receives the provider-issued **opaque** game token in the `nnex` claim of its BAAS identity token, never the OAuth access/refresh token. The guide's general game-login section says **GET** `/api/nex-token`; its Switch 2 recomp example says **POST**. Jamboree here is a Switch 1 title. Confirm the method applicable to the registered client before release; do not guess, retry alternate verbs, or manufacture a token. Honor expiry and rate-limit backoff. Log stage, status and elapsed time, not tokens, codes, account IDs or room secrets.
4. **Route only the required traffic.** The authenticated network configuration (`GET /api/developers/network-config`) provides service/NAT targets and a provider CA. Validate the configuration; keep its trust separate from LAN and from the OS. Verify the original TLS name (SNI), chain and HTTP/2 negotiation for NPLN. Use the session's GameSync endpoint, not a blanket hostname rewrite. Confirm the Jamboree-specific mapping rather than copying another game's tenant or assuming it has a published entry. Treat peer/NAT connectivity as a separate test.

## What to test before calling it supported

| Stage | Pass condition |
| --- | --- |
| Offline fixtures, no accounts | Mock the browser callback and account/config responses. Reject a wrong state, denied consent, expired token, wrong hostname, untrusted CA and missing HTTP/2; assert no credential-bearing request reaches the wrong origin. A failure must not fall back to LAN. |
| Private-mode regression | Run the existing [room](../tools/ci/test_room_rejoin.c) and [adapter](../tools/ci/test_lan_route.c) checks, then verify the normal LAN flow still works with no Nextendo account or public-service request. |
| Separately authorized live test | On the same Jamboree 2.3.0 build, use two distinct consenting accounts. From the game's online menu, create/join a friend room, finish a board turn and minigame, disconnect/rejoin, then sign out. Record matchmaking and playable peer traffic separately. Test presence separately if it is ever advertised. |

No application was registered, account used, or live matchmaking/gameplay tested for this investigation. Until that last gate passes, keep the feature request open and do not advertise Nextendo support.
