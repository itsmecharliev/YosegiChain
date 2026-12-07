### Frame format
```<type byte><payload>\n ```
-**Type Byte**: one ASCII
- **Payload** : type-specific. may be empty
- **Terminator**: `\n`

### Message types
| Byte | Name | Payload | Direction | Purpose |
|------|------|---------|-----------|---------|
| `G` | `GetBlocks` | empty | either | Request the peer's full chain |
| `B` | `Block` | block payload | responder | One block of a chain (sent in response to `GetBlocks`) |
| `E` | `BlocksEnd` | empty | responder | Terminates a stream of `Block` frames |
| `N` | `NewBlock` | block payload | broadcaster | Announce new mined block |
| `P` | `PeerList` | address list | either | Gossip: sender's own address + known peer addresses |


### Block payload layout
| Field | Type | Notes |
|-------|------|-------|
| `index` | uint32 | Block's position in chain; genesis = 0, contiguous from there |
| `time` | time_t (int64) | Unix timestamp at mining time |
| `nonce` | int64 | Mining counter; incremented until hash meets difficulty |
| `prevHash` | string (64 hex chars) | Previous block's hash; empty string for genesis |
| `data` | string | Block payload (arbitrary text; no delimiter or `\n`) |
| `hash` | string (64 hex chars) | This block's SHA-256 hash |


### Choice of using atomic
This is to deal with race conditions. Since we are just dealing with flags,
I will try to use atomic as much as possible for performance.
https://en.cppreference.com/cpp/atomic/atomic

