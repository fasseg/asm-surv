# Network protocol

How two copies of the game talk: `common/net/`. This is written for a reviewer. Every claim names the code that
has to keep it and the test that checks it. Where something is weak, it says so (section 12).

Layers, bottom up. Each one can be read and tested alone.

| File | Does | Trusts |
|---|---|---|
| `bits.[ch]` | bit packing, one call for reading and writing | nothing: every read is bounds-checked |
| `socket.[ch]` | UDP over IPv4 and IPv6, a thread for the server's socket, simulated links | nothing |
| `secure.[ch]` | handshake, packet protection | libsodium |
| `channel.[ch]` | acknowledgements, reliable streams, fragments, congestion control | packets that `secure` proved genuine |
| `host.[ch]` | server and client, limits, moving, LAN discovery | the layers below |

Only libsodium primitives are used: X25519, Ed25519, XChaCha20-Poly1305 (IETF), SHA-512, HKDF-SHA-512, BLAKE2b,
Argon2id, SipHash-2-4, and its random numbers. Nothing is built from smaller parts by hand.

All numbers on the wire are little endian. A UDP payload is never larger than 1200 bytes.

## 1. What it has to withstand

- **Listening** on the path: learns nothing of the content, not who the client is, not the password.
- **Changing, repeating, reordering, inventing** packets on the path: can stop or slow a connection (anybody on the path can
  do that by dropping packets), can never make either side accept data the other did not send, once only, in the
  direction it was sent.
- **Pretending to be the server**: fails when the client has seen the real server before (pinned key). On first contact the
  client has nothing to compare with; see 4.5 and 12.
- **Pretending to be a client**: needs that client's secret key.
- **Flooding from made-up addresses**: costs the server one hash and no memory per packet, and it never sends more bytes
  than it received (4.2).
- **A client with a valid key that misbehaves**: every length, number and count it sends is checked; what it can make
  the server store is bounded per connection (section 6); what it can and cannot fake about its own latency is in
  section 8.
- **Stolen long-term key later**: old recordings stay unreadable (forward secrecy, 4.4).

Not withstood: an attacker who can drop packets can always disconnect people. Traffic analysis (sizes, timing). A
compromised machine at either end.

## 2. Packet types

The low four bits of the first byte.

| Type | Name | Size | Direction | Protected by |
|---|---|---|---|---|
| 1 | HELLO | 1200 | client to server | nothing (then covered by both signatures) |
| 2 | COOKIE | 31 | server to client | nothing, see 4.2 |
| 3 | REFUSE | 12 | server to client | nothing, see 4.6 |
| 4 | ACCEPT | 175 | server to client | handshake key, server signature |
| 5 | FINISH | 158 | client to server | handshake key, client signature |
| 6 | DATA | 25..1200 | both | session keys |
| 7 | QUERY | 256 | anybody to server | nothing |
| 8 | INFO | 193 | server to asker | server signature |

## 3. Identities and key files

An identity is an Ed25519 key pair. A player *is* a public key; so is a server. Names are the game's business.

`sec_identity_load(path, create)`: the file is 40 bytes, `"ASRVKEY1"` and the 32-byte seed.

- Reading: `open(O_NOFOLLOW)`, must be a regular file of exactly 40 bytes, and **refused if group or others have any
  access** (`st_mode & 077`), with a message that says how to fix it.
- Creating: written to `path.<16 random hex digits>.tmp` with `O_CREAT|O_EXCL|O_NOFOLLOW`, mode 0600 (`fchmod` as well,
  so the umask cannot widen it), `fsync`, then `link()` to the real name (or `renameat2(RENAME_NOREPLACE)` where hard
  links are not possible), temporary name removed, directory synced. So there is never a half-written or
  world-readable key file under the real name, and an existing file is never overwritten: if two processes race, both
  end up with the key of the one that linked first.

Tests: `test_net_secure.c` (mode, refusal of a readable file, of a symlink, of a wrong size, race of two creators).

## 4. Handshake

### 4.1 Pattern

**SIGMA-I** (sign-and-MAC with identity protection for the initiator; Krawczyk 2003), in the message layout of
**Noise XX** and with the same shape as TLS 1.3 with client certificates: fresh X25519 keys first, then each side sends
its long-term public key and a signature over the whole conversation so far, encrypted under keys from the fresh
Diffie-Hellman secret. The server proves itself first; the client shows its key only after that.

Why not Noise XX or IK as specified: they authenticate with static Diffie-Hellman keys. Identities here must sign other
things too (server answers on the LAN, later ban lists), so they are Ed25519 keys, and signing the transcript is the
well-studied way to use those. Why not IK (client knows the server key beforehand, one round trip less): on first
contact it does not, and IK gives the client's identity weaker protection.

The protocol name, mixed into every key and signature:

    "asm-surv/1 SIGMA-I XX X25519 Ed25519 XChaCha20-Poly1305 SHA-512"   (with its closing zero byte)

### 4.2 Messages

    client                                              server
      HELLO (no cookie, 1200 bytes)       ------>       no state kept
                                          <------       COOKIE (31 bytes)
      HELLO (with cookie, 1200 bytes)     ------>       state for this handshake is made
                                          <------       ACCEPT (server ephemeral; sealed: server key, signature, ...)
      FINISH (sealed: client key,         ------>       connection is up
              signature, password proof, work)
      DATA                                <----->       DATA

**HELLO**, 1200 bytes:

| at | bytes | |
|---|---|---|
| 0 | 1 | type 1 |
| 1 | 4 | `"ASRV"` |
| 5 | 2 | protocol version (now 1) |
| 7 | 8 | hello id, random; the first 4 bytes are also the number the server writes into DATA packets to this client |
| 15 | 32 | application hash: build and game content, chosen by the game |
| 47 | 32 | client's fresh X25519 public key |
| 79 | 1 | 1 if a cookie follows |
| 80 | 20 | cookie |
| 100 | 1100 | zero. Checked to be zero. |

Bytes 0..78 enter the transcript. The cookie does not (it differs between the two hellos); it is bound in by other
means: the server only goes on for a hello whose cookie it made for exactly this address, hello id and fresh key.

The padding is what makes the rule "**an answer to an unknown sender is never larger than its packet**" hold with
room to spare: every answer of the handshake (31, 12, 175 bytes) is smaller than the 1200 bytes that asked for it, so
the server is useless for reflecting traffic at a victim. `sec_server_filter` drops any hello that is not exactly 1200
bytes. Checked in `test_net_secure.c` ("200000 forged hellos ... answer 31 bytes for 1200"), `test_net_host.c`
("20000 hellos from made-up addresses: 24000000 bytes in, 620000 bytes out, no handshake started") and by the fuzzing
of the host (`fz_h.too_big`).

**COOKIE**, 31 bytes: type 2 | hello id (8) | flags (1; bit 0: "the cookie you sent is no good any more") | work bits
(1; a hint, see 4.7) | cookie (20).

    cookie = time (4 bytes, seconds) || BLAKE2b-128( key = server's cookie key,
                 "asm-surv/1 cookie" 0 || time || address and port (18, zero-padded to 32) || hello id || client ephemeral )

The cookie key is 32 random bytes made when the server starts. A cookie is good for 60 s (`SEC_COOKIE_LIFE`), compared
in constant time. The server remembers nothing for it: making and checking a cookie is one keyed hash (1.5 µs
measured under the sanitizers). The client takes the first cookie only, and a newer one only when the flag says the old
one went stale, at most 4 in all: an attacker cannot keep it busy with cookies.

A cookie proves that the sender can receive at the address it claims. It does not stop somebody who really owns many
addresses; the limits of section 9 do.

**ACCEPT**, 175 bytes: type 4 | hello id (8) | server's fresh X25519 public key (32) | sealed (118 + 16):

| at (inside) | bytes | |
|---|---|---|
| 0 | 32 | server's identity key |
| 32 | 64 | signature |
| 96 | 4 | connection id: what the client writes into FINISH and DATA |
| 100 | 1 | 1 if the server wants a password |
| 101 | 1 | bits of proof of work wanted of unknown keys |
| 102 | 16 | salt for the password (zero without) |

**FINISH**, 158 bytes: type 5 | connection id (4) | sealed (137 + 16):

| at (inside) | bytes | |
|---|---|---|
| 0 | 32 | client's identity key |
| 32 | 64 | signature |
| 96 | 32 | password proof (zero without) |
| 128 | 1 | bit 0: a work nonce follows |
| 129 | 8 | work nonce |

### 4.3 Transcript, keys, signatures

    h0 = SHA-512(protocol name)
    h1 = SHA-512(h0 || HELLO[0..78])
    h2 = SHA-512(h1 || ACCEPT[0..40])                      type, hello id, server ephemeral
    dh  = X25519(own fresh secret, their fresh public)     refused if the result is all zero (libsodium checks)
    prk = HKDF-Extract(salt = h0, dh)
    k_to_client = HKDF-Expand(prk, "asm-surv/1 handshake to client" 0 || h2, 32)
    k_to_server = HKDF-Expand(prk, "asm-surv/1 handshake to server" 0 || h2, 32)

    server signs  "asm-surv/1 server signature" 0 || h2 || server key || connection id, password flag, work bits, salt
    ACCEPT sealed = XChaCha20-Poly1305(k_to_client, nonce 0, associated data h2, the 118 bytes)
    h3 = SHA-512(h2 || ACCEPT sealed part with its tag)
    h4 = SHA-512(h3 || FINISH[0..4])                       type, connection id
    client signs  "asm-surv/1 client signature" 0 || h4 || client key || password proof, work flag, work nonce
    FINISH sealed = XChaCha20-Poly1305(k_to_server, nonce 0, associated data h4, the 137 bytes)
    h5 = SHA-512(h4 || FINISH sealed part with its tag)

    secret_to_server = HKDF-Expand(prk, "asm-surv/1 data to server" 0 || h5, 64)
    secret_to_client = HKDF-Expand(prk, "asm-surv/1 data to client" 0 || h5, 64)

Each handshake key seals exactly one message, so the fixed nonce never repeats under a key. The fresh secrets and
`prk` are wiped as soon as the session secrets exist.

### 4.4 What follows from it

- **Both sides prove a long-term identity bound to the whole transcript.** Each signature covers the transcript hash,
  which covers the protocol name, version, application hash, both fresh keys, the hello id, and (for the client) the
  server's sealed answer, hence the server's key. A signature made for one conversation is none for another, and
  none for another purpose (labels). The session keys are derived from the transcript including both sealed parts.
  Test: `test_tamper` flips the lowest and the highest bit of **every byte of every handshake message** in turn
  (5528 cases) and every single bit of a data packet; none is accepted. The only bytes that may change without the
  handshake stopping are the two unprotected hints in COOKIE (4.6, 4.8). The fuzzing does the same with random changes (`fuzz_handshake_once`: 96312 completed, 27299 stopped by a changed last message,
  none completed with a changed hello, ACCEPT or FINISH in the 100 s run).
- **Client identity hidden from listeners.** It travels only inside FINISH, sealed under a key from the fresh
  Diffie-Hellman secret, and only after the client has checked the server's signature and, if it has one, the pin. A
  listener sees neither key. An impostor server on *first* contact (no pin) does learn the client's public key; that is
  the known limit of SIGMA-I and XX. The server's key is shown to anybody who completes a cookie exchange; servers are
  public.
- **Forward secrecy.** Session keys depend on the fresh X25519 secrets only; the long-term keys only sign. Fresh
  secrets are wiped after the handshake, and the session keys move forward during a connection (5.3).
- **Per-direction keys**, so a packet cannot be reflected back to its sender.
- **Version and application hash** are in the open in the hello, so the server can refuse before doing any work, and
  are covered by both signatures, so nobody can change them without the handshake failing.
- **Key confirmation**: the server has confirmed the keys when FINISH opens; the client when the first DATA packet
  opens. Until then the client keeps resending FINISH.

Known answers: `test_net_secure.c` (`test_flow`) runs the handshake with fixed random bytes (`sec_random_hook`),
recomputes the key schedule of 4.3 and the packet layout of 5.1 with plain libsodium calls written out from this
document, and compares a hash over all five messages, a protected packet and a session secret with a stored value. An
accidental change of the wire format or key schedule fails the test, and so does a document that no longer matches
the code. It also checks that neither identity key appears in any handshake message.

### 4.5 The server's key is pinned by the caller

`host_connect(..., pinned)`: with a pin, a server that shows another key ends the attempt with `NET_KEY_CHANGED`
*before* the client has sent anything about itself or the password. Without a pin, the key it showed is available from
`host_key()` once connected; the game stores it with the favourite and passes it next time (trust on first use, as
SSH). Showing the fingerprint to the player and what to do when it changes is the game's part.

### 4.6 Refusals

- Before the server has spent anything: **REFUSE**, 12 bytes: type 3 | hello id (8) | reason (1) | server's protocol
  version (2). Only four reasons are accepted by the client from it: `NET_VERSION`, `NET_CONTENT` (other application
  hash), `NET_FULL`, `NET_BUSY`. It is not signed. Somebody who can read the hello (it holds the hello id) can forge
  it and end that attempt; the same somebody could drop the packets instead. It does not even have to forge: a copy
  of the hello with one changed byte of the application hash, sent from the client's address, makes the real server
  send the refusal (the fuzzing does this: 2 of 342 joins in 100 s ended with "the server has other game data").
  `NET_BUSY` is retried by `host` for 20 s; the other three end the attempt and the player has to try again.
- After the client has proved its key: wrong password, banned, proof of work wanted, full after all. These arrive as an
  ordinary **protected** DATA packet with a close frame (7.2), so they cannot be forged, and each has a readable text
  (`net_reason_text`). The server keeps such a refusal for 5 s to answer resent FINISH packets with the same bytes.

### 4.7 Password

Optional, set by the server owner. Goal: a listener can never test guesses, and a wrong server never gets the
password.

    pw_key = Argon2id(password, salt from the signed ACCEPT, libsodium's "interactive" cost)
    proof  = BLAKE2b-256(key = pw_key, "asm-surv/1 password" 0 || h4)

The proof travels inside the sealed FINISH. The server compares in constant time and answers a wrong one with the
protected refusal `NET_PASSWORD`.

- A **passive listener** sees only ciphertext under keys from the fresh Diffie-Hellman secret: nothing to test a guess
  against, now or after stealing a long-term key later.
- A **wrong server with a pin set** is turned away before the proof is made.
- The proof is bound to the transcript: it is useless in any other handshake, also against the real server.
- **Limit, stated plainly:** on first contact without a pin, an impostor that the player connects to receives the
  proof and can then test guesses offline, each costing one Argon2id (it chose the salt). It never receives the
  password itself. A PAKE (CPace) would close this; libsodium has none, and building one from its group operations
  would be a home-made primitive. Use a pin for servers that matter, and a password that is not guessable.
- **Online guessing** against the real server costs a full handshake per guess and is slowed only by the limits of
  section 9 (20 handshake packets per second and address by default). The game should count `NET_PASSWORD` refusals
  per key and address if that matters.

The client computes Argon2id on a worker thread (`host.c`, `job_main`), so the game does not stall. The server
computes it once, when the password is set.

Tests: right, wrong and missing password (`test_refusals`, `test_join`); the salt is inside the signed and sealed
ACCEPT, so `test_tamper` covers it; with the worker thread over real UDP in `test_loopback`.

### 4.8 Proof of work for unknown keys

A key costs nothing to make, so a ban on a key alone is weak. The server can ask keys it does not know for work:
`host_config.work_bits` or `host_set_work()`, 0 = off, at most 24.

    BLAKE2b-256("asm-surv/1 work" 0 || cookie || client identity key || nonce (8))  must start with that many zero bits

- **Bound to the cookie**, so to the address, the hello and a 60 s window, and to the key: work cannot be stored up,
  shared between keys or replayed.
- **Cheap to verify**: one hash, and only after the signature was checked.
- **Who has to pay** is the game's call: `admit(ctx, key, from, &known, &role)` sets `*known = 1` for keys on its lists
  (players seen before, wardens), and those are let in without. The server only learns the key in FINISH, so a new
  client first joins without work, is refused with the protected reason `NET_WORK`, and `host` then joins once more,
  this time solving the puzzle on a worker thread. A known player never notices.
- The demanded bits are in the signed ACCEPT. The copy in the COOKIE answer is an unprotected hint that lets the client
  start working before ACCEPT; changed on the way, the client pays too little and is refused, or is asked for more than
  24 bits and gives up (`NET_WORK`): the same power as dropping packets.
- **Cost, measured** on this machine: 5 million tries per second on one core; 20 bits take 0.2 s on average, 24 bits
  3.3 s. 24 is the cap because the work must fit into a cookie's life also on slow machines and in unlucky cases.
- **Limit:** this is a hash puzzle. A graphics card is several hundred times faster than one core. It makes mass
  key-making cost something; it does not stop a determined cheater. It is a speed bump for the game's own judgement
  (`server/guard`), not a wall.

## 5. Protected packets

### 5.1 Layout

    byte 0      type 6, bit 4 = key phase (low bit of the sender's key number)
    bytes 1..4  connection id of the receiver
    bytes 5..8  low 32 bits of the packet number
    then        ciphertext, then the 16-byte tag

25 bytes around the content (`SEC_OVERHEAD`). Content: at most 1175 bytes.

    key   = HKDF-Expand(secret of this direction, "asm-surv/1 key" 0, 32)
    nonce = direction (1) || 0 (7) || key number (4) || packet number (8)
    AEAD  = XChaCha20-Poly1305-IETF, associated data = the 9 header bytes

Packet numbers count from 0 per direction and never go back; the full 64-bit number is rebuilt from the low half as
the value closest to the one expected next (as QUIC does). A number is used once per key and direction, so no nonce
repeats. With a 16-byte tag and 64-bit numbers neither the number space nor the usage limits of the cipher come into
reach (rekeying happens every 2^24 packets at the latest).

### 5.2 Replay

A bitmap over the last 1024 numbers (`SEC_REPLAY`). Older than that, or seen: dropped and counted (`replayed`),
*before* any decryption. The window only moves after the tag was checked, so a forged packet with a huge number
cannot push it. Tests: `test_net_secure.c` (every packet twice, old packets, forged high numbers), fuzzing
(`chan_receive` of the same packet twice must fail the second time: 2.2 million packets).

### 5.3 Rekeying

    next secret = HKDF-Expand(secret, "asm-surv/1 next" 0, 64)

Each direction moves on by itself: the sender switches (every 5 minutes or 2^24 packets, and only after a packet under
the current key was acknowledged, so never two steps at once), and flips the phase bit. The receiver, on a *newer* packet with the other phase,
tries the next key; only if the tag fits does it switch, keeping the old key until everything it sealed lies behind
the replay window, then wiping it. A flipped bit on a forged packet changes nothing. Old secrets cannot be computed
from new ones, so taking over a machine does not open what was recorded before the last rekey.

Tests: `test_rekey` (packets from before and after a change arriving mixed up, the old key dropped after 1024
packets, a flipped phase bit, two steps at once not followed, packet numbers past 2^32) and `test_rough` in
`test_net_channel.c` (key changes every 500 ms during a 3 MB transfer with 10% loss and reordering).

## 6. What a connection can make the other side store

Everything below is per connection and fixed when the channel is made (`chan_config`).

| What | Bound | Code |
|---|---|---|
| message being put together, per stream | `max_message[stream]`: server 64 kB, 64 kB, 4 kB, **0** on the large stream; client the same but 64 MB on stream 3 | `take_fragment` |
| announced total of a fragmented message | checked against `max_message` *before* anything is allocated; memory then grows with the bytes that really arrived (doubling), not with the announced number | `consume` |
| fragments ahead of their turn | window per stream: 64, 64, 64, 1024 fragments of at most 1100 bytes; a fragment beyond it makes the packet malformed | `take_fragment` |
| unreliable message | at most 1159 bytes, never stored | |
| packets remembered for acknowledgement | ring of 256 | `sent` |
| packet numbers | acknowledgement of a packet never sent: malformed | `take_ack` |
| text of a goodbye | 96 bytes | |
| pending handshakes | 4096 slots in all, 8 per address (IPv4 address or IPv6 /64), 10 s life | `on_hello` |
| events waiting for the game | messages of one `host_update`; a host reads at most 16384 packets per update | |

A packet whose content breaks a rule is dropped as a whole from the first bad frame on and counted (`malformed`); the
connection stays, and judging is left to the game. No length read from the wire is ever used for an allocation or a
loop before it was checked against one of these bounds; the bit reader fails closed (after the first bad read every
further read gives zero and the `bad` flag stays).

Tests: `test_rogue` in `test_net_channel.c` (a peer with the right keys sending oversized totals, sizes that do not
add up, far-off sequence numbers, endless fragments, unknown frame types), `fuzz_channel_once` (the same at random,
2.2 million packets in 100 s, 53286 messages really put together between the lies), and the mutation checks of
section 13.

## 7. Inside a protected packet

Written with `bits.[ch]`; all fields here are whole bytes, except the text of a goodbye.

### 7.1 Header

    byte 0      bit 0: an acknowledgement follows; bits 1..7: how long the newest packet was held, in steps of 512 µs
    bytes 1..2  token of this packet
    if bit 0:
      4 bytes   number (low half) of the newest packet received
      2 bytes   that packet's token
      4 bytes   bit i set: packet (newest - 1 - i) was received as well

3 bytes without, 13 with an acknowledgement.

**Token.** 16 bits of SipHash(key, packet number) with a random key that only the sender has (made per channel, never
sent): different for every packet and unknowable without having decrypted the packet. An acknowledgement must repeat the token of the packet it names. So nobody can
acknowledge a packet before having received it (section 8). A wrong token makes the packet malformed.

### 7.2 Frames

One byte of type, then:

| Type | Name | Content |
|---|---|---|
| 1 | PING | none. Asks for an acknowledgement right away. |
| 2 | CLOSE | reason (1), text (length in 7 bits, at most 95 bytes, must be clean UTF-8), padding to a whole byte. The last frame of a packet. |
| 3 | CHALLENGE | 8-byte token. Must be answered from where it arrived. |
| 4 | RESPONSE | the 8-byte token |
| 5 | UNRELIABLE | length (varint), bytes |
| 6 | ACK | a second acknowledgement: delay (1, at most 127), number (4), token (2), bits (4) |
| 0x10..0x1f | STREAM | bits 0..1 stream, bit 2 last fragment of a message, bit 3 a total follows. Fragment number (varint), [total length (varint)], length (varint), bytes |

Varints are at most 10 bytes; one that would overflow 64 bits fails.

### 7.3 Acknowledgements

- Every packet that carries more than an acknowledgement asks for one. The receiver answers after 4 such packets or
  40 ms (`ack_delay`), at once for a PING, and at once when a packet arrives out of turn, so the sender learns about
  holes quickly.
- 32 bits of history: with an acknowledgement at least every 4 packets, each packet is named about eight times; lost
  acknowledgements are covered by the next.
- A packet that arrives too late for the history (more than 32 behind) and packets left behind by a jump are named by
  an ACK frame of their own in the same packet.
- An acknowledgement that was held for more than 65 ms with nothing new is not repeated on later packets: it would
  give a wrong timing sample.
- Lost is: a later packet was acknowledged and this one is older than `max(5/4 · max(srtt, latest), srtt + 4 · rttvar,
  1 ms) + ack_delay`. If nothing at all is acknowledged, a PING goes out after a patience that doubles (probe
  timeout).
- For the game: an unreliable message sent with a tag gets exactly one verdict, **delivered** (the other side confirmed
  the packet) or **lost**. "Lost" can be wrong when the confirmation was what got lost (2 of 823 in the 30% loss
  test); "delivered" is only wrong if the other side lies, which harms only itself (section 8). That is what snapshot
  delta compression needs.

### 7.4 Reliable streams

Four streams that do not hold each other up; within one, messages arrive whole and in order. A message is cut into
fragments of at most 1100 bytes, numbered per stream; a lost fragment is sent again in a new packet. Stream 3 is meant
for large transfers (window 1024 fragments, 64 MB per message), with a progress event per fragment received.
`chan_send` refuses when more than `queue_bytes` wait.

### 7.5 Congestion control

Per round trip: loss takes away half the share that was lost (`cwnd -= cwnd · loss / 2`), so a few percent of random
loss do not collapse the window. Start: doubling until the round trip grows or 5% are lost. Then the rule of
FAST TCP: `target = cwnd · base / seen + 4 packets`, `cwnd = (cwnd + target) / 2`, with `base` the lowest round trip of
the last one to two minutes (at least 10 ms) and `seen` the lowest of this round minus 20 ms of slack (both ends look
at their sockets once per frame). It settles where about 4 packets of ours wait in the path's queue. Window between
4 and 128 packets. `max_rate` caps reliable data with a token bucket (server default 4 MiB/s). Unreliable messages are
not held back by the window: the game sends state at its own rate and should look at `host_budget()`.

Measured in `test_net_channel.c`: 2 MB over a 100 kB/s line in 21.9 s (96% of the line) while small messages on
another stream took at most 149 ms; 3 MB and 1800 small messages over 10% loss, 150 ms delay, reordering and
duplicates in 28 s; 64 MB over a clean simulated line at 68.8 MB/s.

Limits: `base` is a minimum over a window. A path whose delay rises for good is taken for queueing for up to two
minutes; the floor of 4 packets keeps the connection alive meanwhile. There is no pacing below `max_rate`: what the
window allows leaves in one burst per update.

### 7.6 Keepalive, timeout, goodbye

A PING after 1 s without one, answered at once, which also gives a clean timing sample every second. No genuine packet
for 10 s: `NET_TIMEOUT`. Leaving: CLOSE is sent three times, with a reason and a text; the other side reports who
closed (`by_peer`) and why. CLOSE is protected like everything else.

## 8. What a connection's numbers mean (for `server/guard`)

`host_get_stats(h, conn, &s)` can be called at any time, also while the disconnected event is being handled.
`host` and `channel` **measure and count; they never judge or punish.**

| Field | Meaning |
|---|---|
| `chan.rtt_ms`, `chan.rtt_var_ms` | smoothed round trip and its variation (as TCP: 7/8 and 3/4) |
| `chan.rtt_raw_ms` | the same without taking the stated holding time off |
| `chan.rtt_min_ms` | lowest raw sample ever |
| `chan.loss` | share of our packets not confirmed, smoothed per round trip |
| `rx_packets_s`, `rx_bytes_s`, `tx_...` | over the last full second |
| `chan.malformed` | genuine packets (right keys) whose content broke a rule, plus `host_malformed()` calls by the game for messages *it* could not decode |
| `refused` | packets dropped by the per-connection rate limit, before decryption |
| `chan.gap_longest`, `chan.gap_burst` | longest silence between two genuine packets since `host_gap_reset()`, and how many packets came within 100 ms after it ended (lag switch) |
| `chan.forged`, `chan.replayed` | packets with this connection's id that were not genuine. **Anybody** who knows the id can cause these; they say nothing about the player. |
| `moved` | times the address changed (section 10) |
| `host_key()`, `host_role()` | the identity key, and the role byte the server's `admit` gave it (0 = player; admin, warden ... are the game's numbers). `host_set_role()` changes it later. |

A warden (an AI agent of the server owner) is an ordinary client with its own key; `admit` recognises the key, sets
`*known` and its role. `reserved` places beyond `max_conns` are only given to roles other than 0, so a full server
still lets it in.

### How the round trip is measured

By the server alone, from its own packets: the time between sending packet *n* (`sent.time`) and the *arrival* of the
packet that acknowledges *n* as its newest (`take_ack`, `rtt_sample`). Arrival time is taken when the socket thread
read the packet, not when the game got round to it. The client contributes two things:

1. **Which packet it acknowledges.** It must repeat that packet's 16-bit token, which it can only know by having
   received and decrypted it. Guessing works once in 65536 tries; every miss is counted in `malformed`. Test: a client
   acknowledging early was caught 379 times in 380 tries and its measured round trip stayed 100 ms (`test_liar`).
2. **How long it says it held the answer** (7 bits, 512 µs steps). Believed up to 65 ms, and *only if* the result is not
   below the lowest raw round trip of the last one to two minutes; otherwise the raw time counts. So this number can
   remove the client's own honest acknowledgement delay and nothing more.

### What a lying client can still do

- **Look slower: always.** It can sit on every acknowledgement as long as it likes, or on its own packets. No protocol
  can prevent that. Somebody who delays only *some* packets shows up in `rtt_var_ms` and in the difference between
  `rtt_ms` and `rtt_min_ms`.
- **Look faster: never below what was really measured.** By overstating its holding time it can pull `rtt_ms` down
  towards its best real sample of the last one to two minutes, by at most 65 ms per sample, and never below that
  sample. `rtt_raw_ms` and `rtt_min_ms` do not use the stated delay at all.
- **Hide loss.** The 32 history bits are not covered by tokens: it can claim packets it never got. Then the server
  believes snapshots and fragments arrived that did not: the liar's own delta decoding and its own reliable streams
  break. `loss` then reads lower than the truth. It cannot do this for the newest packet, which is the one that is
  timed.
- **Understate its holding time**, which only makes it look slower.
- **The measured party is whoever holds the session keys.** A relay near the server that has the keys measures as near.
  That is the client's real position as far as the game is concerned.
- **Silence and bursts** are measured on arrival at the server's socket and cannot be told apart from a bad line by
  this layer. It reports; the guard compares with the player's history.

## 9. Limits against floods

All on the server; defaults from `host_defaults(c, 1)`.

| Limit | Default | Applies to |
|---|---|---|
| `stranger_rate`, `stranger_burst` | 20/s, 60 | HELLO, FINISH and QUERY packets per address (IPv4 address, IPv6 /64), on the socket thread, before any cryptography but the cookie's hash |
| pending handshakes per address | 8 | `NET_BUSY` beyond; the client retries for 20 s |
| `accept_rate` | 200/s | handshakes started (one X25519 and one signature each), all addresses together |
| pending table | 4096, 10 s | when full, pendings older than 3 s make room |
| `conn_rate`, `conn_burst` | 1000/s, 2000 | packets per connection, **before decryption**; counted in `refused` |
| answers to QUERY | 200/s in all | |
| packets for unknown connection ids | dropped on the socket thread | one atomic table lookup |
| moving | 4 packets/s, burst 8 | packets from another address than the connection's (section 10) |

The per-address table has 4096 entries indexed by a keyed hash (SipHash with a random key), so an attacker cannot aim
at one entry. Under a flood from more addresses than entries, entries are reused and the per-address limit weakens;
the global `accept_rate` and the cookie still hold. Addresses that fail the cookie cost one hash each.

Measured (sanitizer build, simulated network): 20000 hellos from made-up addresses: 24 MB in, 0.62 MB out, no
handshake started. A real address that starts handshakes and never ends them gets 8 places and 12 refusals out of 20
tries, and an honest client still joins meanwhile (`test_strangers`). 24 clients behind one address joining at the
same moment all get in within about 3 s (`test_crowd`; the waits are random).

Limit: the per-connection limit counts before decryption, because decrypting is the expensive part. Somebody on the
path who knows a connection's id and can send with its address can use up its allowance and so drop the player's own
packets. The same attacker could drop them directly.

## 10. Moving to another address

A connection belongs to an address. A genuine packet from another one (NAT rebinding, change of network) does **not**
move it. It makes that address a candidate: the server sends a CHALLENGE there, at most every 250 ms and never larger
than the packet that caused it (37 bytes), and goes on sending everything else to the old address. Only a RESPONSE
with the right 8-byte token, arriving *from the candidate address*, moves the connection, and resets what was learned
about the path. Packets from other addresses are decrypted at most 4 times per second.

So copying a player's packets and sending them from elsewhere moves nothing by itself: the question goes to the
copier's address, and only the player can answer it. An answer that reaches the server from the *old* address does not
count either.

Limit, the same as in QUIC (RFC 9000, 9.3.3): somebody who sees the player's packets and gets copies of them to the
server *before* the originals, from its own address, and hands the server's question on to the player, does move the
connection: the copy of the answer is genuine and arrives from the candidate address. It can read nothing and forge
nothing. If it then does not forward the server's packets, the player hears nothing until two of its own packets win
the race (the first makes its real address the candidate again, the second answers the question). `moved` counts every
switch.

Tests: `test_limits_and_moving` (mirrored packets: no move, at most 20 decryptions, questions of 37 bytes; the
question passed on and answered from the old address: no move; a real move: one switch, no message lost).

## 11. Finding servers

By address or name (`host_connect`; names are looked up on a worker thread, all addresses found are tried), from a
list of favourites kept by the game (with the pinned key), and on the local network:

**QUERY**, exactly 256 bytes: type 7 | `"ASRV"` | nonce (8) | padding (sent as zero, not checked). Sent to the broadcast address of every interface
and to `ff02::1` (`host_discover`), or to one address (`host_query`).

**INFO**, 193 bytes, so smaller than the question: type 8 | the nonce (8) | version (2) | application hash (32) |
players (2) | slots (2) | flags (1; bit 0: password) | name length (1) | name (48) | server key (32) | signature (64)
over all before it with the label `"asm-surv/1 server info"`.

The asker accepts an answer only for a nonce it sent in the last 5 s, with a valid signature, and reports the key that
signed it. An answer therefore cannot be replayed or changed, and one that claims to be a favourite must carry that
favourite's key. What it does *not* prove: that an unknown server is honest about its name or player count. The round
trip to the server comes with it. Tests: `test_lan` (changed answers, answers nobody asked for, short questions).

## 12. Weak points and open ends

1. **Password on first contact without a pin** can be attacked offline by an impostor server (4.7). A PAKE would fix it.
2. **Proof of work** is a hash puzzle, cheap for graphics cards (4.8).
3. **Unsigned REFUSE and COOKIE** let somebody who can read the hello end or delay a join (4.6, 4.8). Dropping packets
   does the same.
4. **Per-connection limit before decryption** can be used up by an on-path attacker (section 9).
   **Moving** can be triggered by somebody who wins the race against the player's own packets (section 10).
5. **Loss can be hidden** by a lying client, to its own harm (section 8).
6. **No path MTU discovery**: packets are at most 1200 bytes, which fits IPv6's minimum of 1280. Paths below that
   fragment or fail.
7. **Congestion control** was tuned on simulated lines and this machine's loopback only, not on real mobile or
   satellite links.
8. **Clock**: `CLOCK_MONOTONIC`. A server suspended for more than 10 s drops everybody.
9. **Not reviewed by a second person.** A security review of `common/net/` and a static analysis are recommended before
   this faces the internet. Neither has been run.
10. Tested on Linux x86-64 only, IPv6 only over loopback and in the simulator.

## 13. Tests

`make test` runs all of these under AddressSanitizer and UndefinedBehaviorSanitizer; `make test-net_bits` etc. run one.

| Suite | Covers |
|---|---|
| `test_net_bits` | round trips of every kind of field, 30000 rounds of random and mutated input |
| `test_net_socket` | addresses, real loopback UDP in batches, the simulated link (delay, jitter, loss, duplicates, reordering, bandwidth), same seed same run |
| `test_net_secure` | known answers; every byte of every handshake message changed; replay; wrong password, version, content, pin; proof of work; cookie flood; rekeying; key files; nonsense into every entry point |
| `test_net_channel` | 30% loss verdicts; 10% loss + 150 ms + reordering + duplicates with 3 MB and 1800 messages; 64 MB; a rogue peer with the right keys; a client lying about acknowledgements; timers; pacing on a narrow line |
| `test_net_host` | joining and every refusal; full server and reserved places; proof of work; crowd behind one address; floods; rate limit; moving; LAN; 128 clients with 2% loss; real UDP on loopback (skips cleanly without sockets) |
| `test_net_fuzz` | a fixed two seconds of what `make fuzz-net` does |

`make fuzz-net FUZZ_TIME=600 [FUZZ_SEED=n]`: seeded mutation fuzzing of all layers in turns, for as long as asked;
prints the seed, the same seed repeats the run.

`make bench-net`: the cost of a full server (section 14).

**Do the tests notice a broken check?** Checks were removed from `channel.c` and `host.c` one at a time and the
suites run. Caught: message size check, window check, acknowledgement token, address limit on hellos, password,
signature on INFO, per-connection limit, "the path answer must come from the candidate address", "FINISH must come
from the address of its hello" (the last two only after tests were added for them: `test_limits_and_moving`,
`test_other_address`). The same was done earlier with nine checks in `secure.c`; all were caught.
**Not caught** when removed: "acknowledgement of a packet never sent" (`take_ack`; the token check behind it refuses
the same packets except once in 65536), and the comparison of the 8-byte token in `on_path` when the address
comparison stays. Both checks are in the code; no test fails without them.

## 14. Cost

`make bench-net`, optimised build, 128 clients over real UDP on one machine (clients in a second process), 10 s; each
client sends 30 unreliable messages of 40 bytes per second, the server sends each 20 of 400 bytes per second. CPU time
is the whole server process: the thread that calls `host_update` at 60 Hz and the socket thread.

| | default (`ack_delay` 40 ms) | `ack_delay` 55 ms |
|---|---|---|
| server CPU per second | 36.4 ms | 31.9 ms |
| CPU per packet in or out | 4.7 µs | 4.6 µs |
| packets out per client and second | 28.1 (20 states and 8 bare acknowledgements) | 21.8 |
| packets in per client and second | 32.0 (30 inputs, keepalive and acknowledgements) | 32.0 |

The machine was shared with other work during the measurement; one run each.

**Bytes per packet** (UDP payload; IPv4 + UDP add 28, IPv6 + UDP 48):

| | bytes |
|---|---|
| protection: type and key phase 1, connection id 4, packet number 4, tag 16 | 25 |
| channel header with acknowledgement: 1 + token 2 + number 4 + token 2 + history 4 | 13 |
| channel header without acknowledgement | 3 |
| per unreliable message: type 1, length 1 (2 from 128 bytes) | 2..3 |
| per reliable fragment: type 1, number 1..3, [total 1..4], length 1..2 | 3..10 |

A 100-byte unreliable message travels in 140 bytes, 130 when there is nothing new to acknowledge. Measured in the
bench: 77.4 bytes per packet in for 40 of payload, 440 out for 400 (325 on average with the bare acknowledgements of
38 bytes).

---

# Part two: the game on top

`common/net/proto`, `interest`, `snapshot`, `server`, `client`, `predict`, with `server/main.c` (the dedicated server)
and `client/linux-x86_64/app/online.c` (the game's side), `server/net/things`, `own`, `folk`, `admin`. `PROTO_VERSION` is 7. What
is still open is listed in section 24. Single player does not pass through any of this: `sim_tick` is called
directly, the replay digest of `tests/test_replay.c` is unchanged.

One rule carries the rest: **the server owns the simulation, a client owns nothing but its keys and its inputs.**
A client sends what the player pressed and which orders he gave. Everything else it is told, and only as much of it
as the player could perceive.

## 15. Streams and messages

Every message starts with one byte of type. Reliable ones travel on a stream of the transport (section 7),
snapshots and inputs unreliably. One function per message does reading and writing (`proto_*_x`), so the two
cannot drift apart; a reader checks every number against its range and, where a content table is given, against it.

| Type | Direction | Stream | Content | Largest, bytes |
|---|---|---|---|---|
| `PM_HELLO` | c → s | control | protocol version, content hash, name | 33 |
| `PM_WELCOME` | s → c | control | seed, version, rules (online, pvp, raze, decay), map (`world_map`: 0 the region of five lands, 1 the dry basin; since version 6), which making of that map (`gen`; since version 7) | 12 |
| `PM_READY` | c → s | control | hash of the generated terrain, hash of the layout | 16 |
| `PM_ENTER` | s → c | control | player slot, the server's tick in full (64 bits), time of day | 19 |
| `PM_ROSTER` | s → c | control | one line of the list: slot, here, away (the body stands, its owner left), role, crew, person, the player's permanent number, ping, name | 37 |
| `PM_INFO` | s → c | control | the server's name and note, places, rules, the receiver's role, how long a body stays (30 s, 300 s after a fight) | 56 + texts |
| `PM_PINGS` | s → c | control | round trips that moved by 5 ms or more, every 5 s | 3 per player |
| `PM_CHAT` | both | control | a line to all or to the crew; down also the server's own notices, among them of what somebody died ("Ada was killed by a wolf"), to everybody but the dead | 200 |
| `PM_HUSH` | s → c | control | your last line was not passed on: wait so many tenths of a second | 2 |
| `PM_ADMIN` | c → s | control | a console line. Carried out for admins; wardens may read cases; anybody else is told no | 200 |
| `PM_BANS` | s → c | control | to admins: who is banned (number and name), 16 a message, the whole list when it changes | 383 |
| `PM_CASE` | s → c | control | to admins and wardens: one case as the guard wrote it, a line of JSON | 2048 |
| `PM_INPUT` | c → s | unreliable | newest sequence number, the tick the client showed, the last 6 inputs | 48 |
| `PM_COMMAND` | c → s | state | one `sim_cmd`, with up to 24 bytes of text (a crew's name) | 66 |
| `PM_SNAPSHOT` | s → c | unreliable, with verdict | section 18 | budget |
| `PM_SHOTS` | s → c | unreliable | what flies, burns or lies armed near you: up to 48, with every snapshot while there is any | 863 |
| `PM_MATES` | s → c | unreliable | where the people of your crew are, to the metre, once a second, wherever they are | 83 |
| `PM_EVENTS` | s → c | events | up to 48 `sim_event`s | 53 each, 11 to 15 typically |
| `PM_OWN` | s → c | state | one's own, a row of sections each there or not: bag, crafting queue, research, skills, the rest (bed, what is open, counts, the caves one has been in), the open container, the open device's panel, one's person (crew, invitation, rights, counts), one's looks (look, blows taken, what one is seen doing, and while dead of what one died: kind 5 bits, then whose or what 13 bits), where one's remains lie (up to 6 places to the metre: count 3 bits, 34 bits each), the raids that concern one (up to 3: base 14 bits, state 4, the tick the warning or the raid runs out as a varint, the place to the metre 34), the water network of the device one looks at (1 bit whether there is one, then the device 14 bits, 1 bit not drinkable, and as varints tenths of a litre a minute made and used, litres stored and held: about 7 bytes). The chests one may craft from (`stock_chests`, since version 7): how many, then of each its container, its slots, a mask of the changed slots and those stacks; what does not fit follows in the next message. Looked at 5 times a second and after an accepted order. The sections' mask is 13 bits | 313, 494, 109, 14, 27, 263, 456, 60, 44, 26, 48 (about 12 a raid in practice), 14 (about 7 in practice), 4096 (chests, a message of their own) |
| `PM_FOLK` | s → c | state | who is who: up to 96 people (index, name, crew, slot while in the world), crews (members, founder, name) or bases (holder, size) | 22, 55, 4 each |
| `PM_THINGS` | s → c | bulk | what stands and lies in one 256 m square: pieces (with owner, lock, base), devices (with their user), links, containers from outside, drops, changed nodes; or "gone" | 32, 18, 6, 19, 40, 7 each; 30,000 a message |
| `PM_SETTLED` | s → c | bulk | all that is near you has been told: after joining and after every larger load | 1 |

Indices take the bits their limit needs (`MAX_PLAYERS`, `MAX_CREATURES`, `MAX_PIECES`). The constants set the
widths at compile time, so both sides must be the same build: the app hash of the handshake (section 4) contains
`PROTO_VERSION` and the content hash and refuses others before a byte of game data is exchanged. Raising a limit
means raising `PROTO_VERSION`.

## 16. Joining

```
client                                   server
  HELLO  version, content, name    →     refused with NET_VERSION / NET_CONTENT if different
                                   ←     WELCOME  seed, map, gen, rules
  makes the world from the seed, the map and gen (terrain, layout: seconds)
  READY  terrain hash, layout hash →     refused with NET_CONTENT if the world came out differently
                                   ←     ENTER  slot, tick, time; ROSTER for everybody present
  first INPUT                      →     from here on snapshots, events, pieces
```

- The world is never sent: both sides generate it. Only the seed crosses, and two hashes come back
  (`proto_terrain_hash`: all heights; `proto_layout_hash`: every node and loot spot with its kind and place).
  A node is told only while it is not as the map makes it: its number (17 bits), what is left of it and 2 bits for
  standing, felled (a stump) or cleared (nothing, where somebody built before the tree was there: section "Save" of
  `design.md`). The 31,000 to 36,000 trees of the woods that stand untouched cost nothing on joining or after.
- Who one is goes by the public key of the connection (`sim_player_join`): a key that was here before gets its person
  back, as they left or into the body that still stands; a new key is a newcomer at the shore; a key that is in the
  world already is refused with `NET_BUSY`, a banned one with `NET_BANNED`, and a new key from an address that
  brought in its share of strangers today (`--newcomers`, 8) with `NET_FULL`. The world's own first character
  belongs to the host's key or to nobody.
- **Leaving**: a connection that ends calls `sim_player_logout`. The body stands for 30 s, or until 5 minutes after
  its last fight with another player, moved by the simulation alone; the list shows its line as away, and it goes
  with `EV_PLAYER_GONE`. Coming back before that takes the body over as it is. Only a kick, a ban or the guard's
  verdict take it out at once (`sim_player_leave`).
- World state is held back until the first input arrives. A snapshot that reaches a client before it has processed
  ENTER would be thrown away while the transport reports it delivered, and the server would believe the client
  knows what it does not.
- A connection that is not playing after `SERVER_JOIN_SECONDS` (180) is closed with `NET_TIMEOUT`; one that sends
  3 messages that make no sense before it plays, with `NET_KICKED` (`network_in`). Tested: `test_strangers`.

## 17. Inputs, the server's step, prediction

The server steps at 60 Hz (`server_tick`): network in, guard, `sim_tick` for the world with every network player
on hold, then each player's inputs, then news out.

- **Inputs** leave the client 30 times a second, each packet repeating the last 6 (`PROTO_REPEAT`), "same as the one
  before" costing a bit. Two lost packets in a row lose nothing; measured at 5% loss: 0 inputs
  made up, 0 late in 4800 (`test_online_join`).
- The server consumes **one input per tick and player** (two when more than 3 wait, three when more than 6), so bodies
  move evenly whatever the arrival pattern, and asks `guard_take_inputs` first: a clock that runs fast is evidence,
  not movement. After 15 ticks without input the body gets idle inputs.
- Inputs are quantised (`proto_input_snap`) **before** the client predicts with them, and both sides clean them with
  `sim_input_clean`: the server replays exactly the numbers the client used.
- **Prediction** (`predict.c`): the client steps its own body with the real `player_tick` on its copy of the world,
  keeps 128 inputs, and on every snapshot takes the server's exact body (`proto_self`: positions and velocities as
  raw floats), replays what is not confirmed yet and compares. Under 1 cm: nothing. Up to 4 m: the difference becomes
  a visual offset that fades (0.86 per tick). More: a snap.
- **Orders** (`PM_COMMAND`) are reliable. Each passes `guard_take_command` (rate by class) and then
  `sim_cmd_check` in the simulation, which trusts nothing in it (`docs/design.md`). Refusals go to the guard as
  evidence. A client never states a result, only a wish.

Measured, two clients, 40 s of walking, turning, strafing, jumping (`test_online_join`, simulated link):

| link, each way | corrections | others off by, mean / worst | shown ahead of the news |
|---|---|---|---|
| 0 ms, 0% | 0 | 6 mm / 67 mm | 0.00% of ticks |
| 75 ms, 5% loss, 10 ms jitter | 1 of 67 mm | 8 mm / 148 mm | 0.22% |
| 150 ms, 5% loss, 10 ms jitter | 0 | 9 mm / 250 mm | 0.13% |

## 18. Snapshots

20 a second per client (`PROTO_SNAP_TICKS` = 3), one datagram each, never fragmented.

```
type 8 | tick 32 | newest input taken 32 | own body, exact | [own numbers] | [sky] | entities ... | 0
entity:  1 | kind 1 | index | groups 1..16 | the groups' bits
groups:  MOVE position 3 x (8 mm, 16 mm in height), velocity 3 x 9 bits      LOOK yaw 11, pitch 9
         GEAR players: look 25, held item, what is worn. Creature: its kind   ACT creature: 8 flags, 4 bits of animation,
         16 = gone                                                                 health follows 1: health 7 (1..127 of 127, 0 dead)
                                                                                   player: 9 flags, draw 4, loaded 1, blows 8, side 2,
                                                                                   does something 1: what 4, argument 3, since 16
```

- **Per client baseline**: for every entity and group the server remembers the hash of what that client was last
  sent (`replica`). A group goes out when its hash differs. A group that did not change costs nothing.
- **A creature's health** has no group of its own: it rides on ACT behind one bit, and only for the clients who are told
  it (section 19). The baseline is "whole", which is never sent: a creature nobody hurt costs the one bit when its ACT
  goes anyway, and nothing else. A wound alone sends ACT again with the health behind it, 36 bits with the entity's
  header; mostly the creature flinches in the same tick and ACT goes anyway, then it is 7 bits. The health is rounded up
  to 127 steps, so only the dead show nothing. Measured in `test_online_fates`: twenty wounds in ten seconds are 97 bytes
  more to who is told than the same ten seconds without, 4.8 bytes a wound; a wounded creature that stands costs nothing.
- **What somebody does** (emote, eating, sitting ...) goes as the low 16 bits of the tick it began, never as time gone by,
  which would be news in every snapshot. The receiver completes the tick when the group arrives; a thing that has lasted
  longer than 18 minutes shows a wrong, but harmless, moment of its clip to who comes into view then.
- **One's own body at rest**: `proto_self` says in one bit that the body sits or lies, so the prediction never walks it off;
  how and where comes with `PM_OWN`, on change only.
- **Loss**: each snapshot carries a tag; the transport says delivered or lost (section 7). What was in a lost one and
  has not been sent again since is marked to go again (`lost`). No acknowledgement numbers of our own, no full
  snapshot ever. Tested at 30% loss: a single change, "gone" and "back" all arrive, 0.58 s at worst
  (`test_loss`; without the resend 5 of 24 changes never arrive).
- **Priority**: candidates gain urgency every time they wait, faster the nearer they are; new ones and changes of
  what somebody holds or wears jump the queue. The most urgent that fit are packed (`snap_build`).
- **Budget**: `DOWN_BYTES` = 22000 a second per client covers everything: what events and pieces took since the last
  snapshot is taken off it, and the transport's own estimate of the path (`host_budget`) caps it further.
- Each entity is put into wire form once per tick and shared by all receivers (`snap_cache`).
- The receiver's own numbers (health and so on, `proto_body`) and the sky go only when they change; the clock once a
  second.

## 19. Who is told what

**What a client is never sent cannot be shown by any cheat on it.**

| | Sent to a client |
|---|---|
| its own body, health, hunger, weight, spawn | yes, exact |
| other players: place, view, held and worn item, pose, bow draw, loaded or not, asleep, what they are seen doing and since when, the side a blow came from | within 250 m and not hidden |
| other players: health, bag, research, skills, name of what they craft | never. A hit shows as a counter going up |
| other players: their look (sex, face, skin, hair and its colour, eyes, shirt) | with the above. The choices themselves (`look_make`), drawn from a hash of the public key; no more of the hash travels or is saved. The same key gives the same visible look on every server, by design |
| creatures: place, kind, clip | within 250 m and not hidden |
| creatures: health, in 127 steps | only what a bar needs, and only of those within 40 m, those that are after you, and those you hit (until they are out of your view): `vital_update`. Everybody else's copy shows them whole |
| creatures: target, mode | never |
| pieces, devices, links, containers from outside, drops, felled trees and mined rocks | by 256 m squares of the map around the player (`things.c`); health and stability included |
| whose a piece is, how it is locked, which base it belongs to; who works at a station | with the piece and the device |
| container contents, a device's numbers | only while one has it open, and only to who has it open (`own.c`) |
| contents of the chests around | only of those one may craft from: storage in a base of one's own or one's crew, within 40 m, that its lock lets one use (`own_stock_make`) |
| one's own bag, queue, research, skills, bed, counts; one's person: crew, invitation, rights | to oneself (`PM_OWN`) |
| where one's remains lie that still hold something | to oneself, wherever one is: on coming in and when the list changes (`own_graves`, kept from the containers' stamps, not by looking through all of them). Nobody else is told; who is near sees the bag itself like any other thing |
| a raid on a base: that it is announced, how long until it comes or gives up, which wave, where its middle is | to the base's holder and their crew wherever they are, and to anybody within 200 m of it (the client shows it within 150 m, as the simulation does: `raid_at`), in `PM_OWN`, only when the state changes: the countdown is counted by the client from the tick it ends at. A raid of one wave is 3 messages to its owner. Everybody else knows neither of the raid nor where the base is |
| the water network of a device: litres a minute made and used, litres stored and held, whether it is drinkable | to who looks at a device on pipes (the simulation's own target of that player), in `PM_OWN`: looked up at most twice a second while one keeps looking, sent only when a number changed, taken back when one looks away. Building mode's pipe line shows it. Nobody else is told, and of the power grid a client still knows only whether it has power |
| of what somebody died | the kind and whose blow it was to the dead (`PM_OWN`, also on coming back while dead); to everybody else one line of chat with the names, and no place |
| people: name, crew, slot | everybody in the world, one's own crew, the owners and holders of what one was shown (`folk.c`) |
| crews (name, founder, members) and whose base is whose | everybody: it says nothing of where anything is |
| who was asked into which crew, when somebody was last here, what those away left where, their keys | never. One's own founder's last visit is told to the crew |
| where the people of one's crew are | to the crew, once a second, to the metre (`PM_MATES`) |
| the list: name, role, crew, ping, a permanent number per player | everybody. The number is a keyed hash of the player's key under a secret of the server: the same in every session there, useless anywhere else |
| bans, the guard's cases | admins; cases also to wardens. Cases hold numbers and fixed words only |
| what flies, burns or lies armed | within sight range, with the snapshots (`PM_SHOTS`) |
| the simulation's secret, the state of its dice, decoy bookkeeping, the guard's verdicts | never |

- **Hidden** (`interest.c`): beyond 40 m a player or creature is told only while one of six lines is free: to head
  and chest, 2 m to either side of the body, to where it will be in half a second, and from where the eye will be in
  a third. After 2 s without a free line it is dropped ("gone"). The margins mean that somebody stepping out of cover
  is known before he is in view (tested: known at least a tick and at most 4 s before the first free line to the
  body, `test_hidden`; without the margin lines that test fails). Within 40 m everything is told: steps are heard
  there anyway.
- **Cost for a crowd**: nobody within 40 m costs a ray. For the rest each client gets a few looks per tick; those not
  told at the moment come first and in turn, the remainder checks whether those told are still in view. Nobody is
  dropped without having been looked at. 128 in one spot: 22,000 rays a second, 1.9 ms per tick with everything.
- **Events** go to who `sim_event_for` names (range, addressee). What a player out of sight does is passed on within
  40 m only. Of the small sounds of others (steps, jumps, landings, splashes) at most the 2 nearest per tick.
- **Things**: the simulation stamps what changes (`common/sim/stamps.c`); the server keeps, per client and square, the
  stamp up to which it was told, and sends what is newer. A square that is new to a client is a download on the bulk
  stream at the line's own pace, the snapshots keep their share; `PM_SETTLED` says when all of it is there.
- **May I?** A client asks its own copy with the simulation's own functions (`sim_may`, `sim_may_open`,
  `claim_problem`) before it offers anything, so the copy must give the server's answer: owner, lock and base travel
  with every piece, the user with every station (the time it stays theirs as ticks that are left), and `folk.c`
  tells the people those numbers name. Changes are looked for three times a second and reach a client within
  about half a second. The client's `sim.tick` is the server's (in full with `PM_ENTER`, then by the snapshots'
  clock), because the crew window and the rules compare times in it. For the few seconds in which a copy can be
  behind, the simulation calls a refusal late, which is no evidence (`sim_rights_fresh`).
  `tests/online_compare.h` asks all three rights of every piece in reach on both sides, and checks that a copy
  holds nothing of anybody else's invitations or absence.
- Tested by `test_secrets`: every plaintext message of a session is searched, at all 8 bit offsets, for the
  simulation's secret, the dice, the other player's health and records. And differentially: two runs that differ
  only in what is the other player's alone (health, hunger, bag, research) must send the first player bit-identical
  bytes. (With the other's health leaked into the hit counter, both checks fail.)

## 20. Others on the screen

`client.c` fills a `sim` of its own (the game's scene and windows read it as they do in single player).

- Others are shown `DELAY` = 6 ticks (100 ms) in the past, between two known states. When news arrives late the delay
  grows to at most 14 ticks and shrinks again.
- Without news a body continues along its velocity for at most 15 ticks, then stands.
- Each group keeps its own tick: a late "look" does not move a body back.
- Creatures far from every player are stepped only every 3rd or 8th tick by the simulation; they get a matching
  extra delay each, or they would hop.
- The client's clock follows the least delayed snapshots, not the average.

## 21. Hits

A player aims at what he sees, which is `view` ticks old (the tick his client showed, sent with each input). For the
length of an attack the server puts the other players and creatures within 300 m back where they were at that tick
(`look_back`: positions only, the physics world is not touched), as far as `guard_rewind_ms` allows: never more than
250 ms, never more than the measured round trip explains. Measured with fists on a dodging target at 100 ms round
trip: 35 of 36 blows land, 17 of 36 without (`test_rewind`).

What is shot flies, so it is as old as the shooter's view: it goes through the ticks since then at once, past everybody
where they were in each of them, and on with the world from there (`shots_catch_up`). With a rifle at 15 m, same line:
20 of 20 bullets hit, 9 of 20 without. The price is the usual one: a target may be hit up to 250 ms after stepping
behind cover. Rockets, grenades and mines do not catch up.

The guard is fed from here: for every player the body nearest to his crosshair where he saw it, in sight or not,
whether a shot followed, and whether it hit (`guard_aim`).

## 22. Decoys

`guard_decoy_tick` may ask for a decoy for a suspect: a body that no honest player can see (placed out of sight).
On the wire it is a creature like any other: same message, same groups, a creature index that is free in the
simulation and unknown to that client. Only that client is sent it. Aiming at it is evidence. Tested: `test_decoy`
(the suspect's client shows a living creature of a real kind for seconds, at the number the next real creature would
have got, at a place never in her sight; the other client is told nothing).

## 23. Limits on what a peer can do

| Attempt | Answer | Test |
|---|---|---|
| garbage or truncated messages while playing | dropped, counted (`host_malformed`), evidence `EVI_MALFORMED`; with `kick_proven` out after 0.5 s | `test_insider` |
| well-formed orders for anything: other people's pieces, slots, containers, far places, huge numbers | judged by `sim_cmd_check`; Ada's body, bag and pieces untouched after 1,400 judged and 1,800 rate-limited orders | `test_insider` |
| hitting other players where the server does not allow it | no damage; the control run with pvp on shows the same blows landing | `test_insider` |
| server-only messages sent by a client, right messages on the wrong stream or in the wrong state | malformed | `test_insider`, `test_strangers` |
| holding a place without joining | `NET_TIMEOUT` after 180 s, `NET_KICKED` after 3 bad messages | `test_strangers` |
| a server that sends nonsense | the client drops and counts it, its world stays sane; 40 recorded games played back with 535 messages spoilt (400 games with `ONLINE_TIME=1`) | `test_lying_server` |
| every message decoder | 300,000 rounds of random and mutated bytes per run: no bad read, every value in range | `test_online_proto` |

## 24. Weak points and open ends

1. **The screens have been used by two real games on one machine**: founding, inviting, joining, a locked chest and an
   open one, an exchange through it, a workbench, chat, kick, ban and pardon, a server that stops and comes back, hosting
   from the menu and joining with a wrong and the right password. Not yet: two machines, handing a crew over, removing
   members, hosting an existing save, muting.
2. **Rights are known a moment late.** A lock or a crew that changes reaches the other clients within about half a
   second. Until then a copy may say yes where the server says no; the simulation counts such a refusal as late for
   5 s (`sim_rights_fresh`), so it is no evidence. A client that asks a third time after 5 s is not honest.
3. **Decoy index**: a decoy takes a creature index that is free at that moment. If the simulation hands the index to
   a real creature later, the decoy moves to another index, which a careful observer could tell from a real creature
   (those keep their index for life).
4. **Hits on far creatures**: their extra display delay (section 20) is not part of `view`, so a shot at a creature
   more than 55 m from every player is judged up to 130 ms too late.
5. **Everybody in one spot**: with 128 players within 40 m of each other the budget holds (22.7 kB/s) by renewing
   each other player 11 times a second instead of 20; the display delay grows to match.
6. **Coming back too fast**: a client whose line broke and who returns before the server has noticed (10 s without a
   packet) is refused with `NET_BUSY` until then. After that it gets the body that still stands.
7. **A lying server** can show a client anything about the world; that is what a server is. It cannot make it
   read or write out of bounds (section 23). Pinning the server key (section 3) says which server it is.
8. **Bans go by key**, and keys are free. The limit on new keys per address lives in memory (1,024 addresses, forgotten
   at a restart) and counts a key the first time it is let in. The list sent to an admin's screen ends at 256 of the
   server's 1,024 bans; `bans` in the console answers with as many numbers as fit a line.
9. **People a client was told of** (an owner of something it saw) stay known to it for the session, with name, crew
   and whether they are in the world. The list tells the last of these to everybody anyway.
10. **The world is copied inside a tick** before it is written (`sim_copy_state`, section 25 has the cost); the writing
    itself is another thread's. A server that is killed, not stopped, loses up to five minutes.
11. **Where crew mates are** travels unreliably once a second and is shown for 5 s after the last word; a mate who
    leaves the crew disappears from the map only then.
12. The guard does not watch a body whose owner has left. It can be hurt and killed like any other.

## 25. Tests and cost of part two

| Suite | Covers |
|---|---|
| `test_online_proto` | round trips, exact values, ranges, canonical inputs, fuzz of every decoder |
| `test_online_join` | join, walk at three link qualities with the numbers of section 17, leaving |
| `test_online_world` | copies against the server's truth (things, bodies, creatures, clock, sky, own numbers, events once, who is who and every right asked on both sides); what flies; chests, crafting, sleep, death; hiding; secrets; corrections; look back; decoy; 30% loss; talk; the admin's console; joining a world of 30,000 pieces |
| `test_online_fates` | a creature's health reaches who is near and who fights it, to a step of 127, and not who watches from afar; what it costs; of what one died (a wolf, cold against hunger, a fall, another player, their turret, one's own explosive) on one's screen, also after coming back dead, and as a line to the others and not to oneself; where one's remains lie, to the owner alone, on coming in far from them, merged when side by side, gone from the list when emptied; emptied remains gone on every copy |
| `test_online_orders` | the orders that came with protocol 5, sent by a client: a vessel filled at a pond and never beyond what it holds, also with E sixty times a second (three quarters dropped at the door), "Salt water" at the sea, nothing from dry land; the second click that removes what others rest on (not from afar, not on another's piece, not by another's click, not after five seconds); another's chair, an emote that does not exist, picking up from 6 m; none of it by the dead |
| `test_online_orders` (pipes) | who looks at a tank is told its water network as the server sums it, a pipe and a litre more arrive within a second, nothing is sent while nothing changes, who looks elsewhere is told nothing, and looking away takes it back |
| `test_online_raid` | a raid started on the server: warning and countdown on the owner's copy within 0.3 s of the server's, nothing more sent while it counts; told to a stranger who comes within reach and taken back when he leaves; nothing, and no place, to who is 900 m off; the owner hears of it from 600 m; waves, a clock set anew, and the three ends (beaten, done their damage, give up) with their words |
| `test_online_doing` | a line of chat and how long the speaker is seen speaking, muted or not; looks, emotes, chair, bed, blows, running, swimming: the server, her own copy and his copy of her agree, at 0 and 60 ms with 4% loss; nothing is sent while nothing changes; emotes are rationed |
| `test_online_people` | crews, invitations, locks and claims asked on the copies; crew talk and crew positions to the crew alone; the body that stays and coming back into it; kick, ban, unban, the ban file; cases to admins and wardens; new keys per address; the world saved, loaded and joined again |
| `test_online_play` | the play bot's game through a client, the guard and the server's door; the copy compared on the way |
| `test_online_crowd` | 128 fake players: bandwidth against 25 kB/s down and 4 kB/s up, tick cost, nobody suspected for playing, also on a bad line |
| `test_online_fuzz` | section 23 |
| `make load-test` | the real server program and 128 real clients over UDP on one machine, among them six who cheat; `LOAD_TIME` in seconds (not part of `make test`) |
| `build/plain/bench_sim online` | a town of 30,000 pieces on a server, 128 clients at 150 ms each way and 5% loss playing by the rules (not part of `make test`) |

**Do the tests notice a broken rule?** Removed or broken one at a time: health leaked into the hit counter
(caught by two checks), the margin lines of hiding (caught), resending after loss (caught, after `test_loss` was
added for it), "only the owner may break a piece" (caught). Not a mutation but a control: with fights allowed the
insider's blows do hurt. For protocol 4: crew talk passed to everybody, no body left standing, bans not asked at the
door, owners' names not told, one's invitation not told, everybody's record told to everybody (each caught);
absent crew members not told (not caught at first: `test_online_people` now joins with a mate away).

**Bandwidth** per player, 128 players, bytes on the wire including IPv4 and UDP headers (`test_online_crowd`):

| | down, mean | down, worst player | up | knows | others renewed |
|---|---|---|---|---|---|
| evening: 8 camps of 8, 8 bands of 4, 32 alone | 4.6 kB/s (payload) | 8.1 kB/s | 3.58 kB/s | 6.7 others | 20.5 /s |
| all within 30 m of one point | 22.7 kB/s (payload) | 24.4 kB/s | 3.58 kB/s | 127 others | 11.5 /s |

**Server tick** with 128 players, optimised build, one thread (`ONLINE_TIME=1 build/plain/test_online_crowd`, a flat
test world): about 1.0 ms on average spread out, 1.9 ms all in one spot, of 16.7 ms available.

**A town on a server** (`ONLINE_TIME=1 build/plain/bench_sim online`): the generated world with 30,000 pieces, 3,000
machines and 500 creatures, 128 clients at 150 ms each way, 10 ms jitter and 5% loss, every one sending the orders
and held keys of the test driver, every fourth hunting. Ten minutes of game time, one run, on a machine that was
shared with other work:

| | |
|---|---|
| tick | 3.18 ms on average, 3.79 at p99, 4.36 at p99.9, 6.36 at worst (goal 6 / 14) |
| down, to each | 6.83 kB/s: positions 5.52, things 0.52, events 0.68, what flies 0.08, own 0.01, who is who 0.012 |
| orders | 67,139 sent, all of them judged by the simulation, none held back by the limits |
| the guard | no evidence against anybody, score 0.0, nobody put out |
| all 128 in their own bodies | 4.3 s of game time after the first knocked |

**Half an hour with 128 clients** (`make load-test LOAD_TIME=1800`, 22 December 2026, everything on one machine, so no
word on real lines; the bots walk in ten groups, build nothing, and six hunt):

| | |
|---|---|
| tick | 2.7 ms on average, 13.3 at worst, none lost; 16 to 25% of one core |
| down, to each | 13 to 22 kB/s on average, 23.0 for the worst off in any minute |
| up | 2.8 kB/s |
| memory | 145 MB, 157 from the first save on, 158.5 at the end |
| honest | 122, none suspected, none put out |
| the cheats | bad orders proven and kicked after 10 s; fast clock, order flood, snap aim and the one who watches through walls suspect; chat flood held back by its limit, which is no evidence |

**Joining a world of 30,000 pieces** that sixteen people own (`test_big_join`): over 20 Mbit/s and 30 ms playing after
0.72 s, everything there after 2.9 s; over 2 Mbit/s after 5.2 s. 934 kB of things (31 bytes a piece with owner, lock
and base). Copying such a world to save from takes 1.0 ms inside a tick; writing the 1.6 MB takes 24 ms on the other
thread (`build/plain/bench_sim load`).
