# Private peer adapter selection

If a host or friend IPv4 is configured and no adapter is explicitly selected, the runtime asks the OS
which local source address it would use to reach that destination on the lobby port. It does not send
a packet or establish that the host is reachable. If there is no matching source, the earlier subnet
and adapter preferences still apply. Without a known peer or with an explicit adapter, the existing
selection behavior is unchanged.

The Linux fixture in `tools/ci/test_lan_route.c` exercises the actual selector against controlled
interface and route answers. It covers a routed /32 reached by host IP or peer-list IP, overlapping
physical and virtual prefixes, explicit adapter selection, no configured peer, and route lookup
failure. It neither starts a VPN nor changes OS routing. A peer outside a point-to-point interface's
displayed subnet is not necessarily unreachable.

Discovery by broadcast and joining an explicit host are different. The service answering a connection
check does not prove a whole turn or recovery after a tunnel interruption. Passing these fixture cases
is not a certification of any VPN provider.
