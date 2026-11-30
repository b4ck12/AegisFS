# Role 1: Core Protocol, Networking & Concurrency Lead (14.28%)

**Pillar:** Communication  
**Branch:** `feat/p1-common-protocol`  
**Target:** Build `libaegis_common.a` — the zero-dependency C11 communication, serialization, integrity, logging, and thread-pool backbone shared by every daemon and client.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `include/aegis_types.h` | Shared enums, error codes, constants, core structs (steward Day 1 freeze) |
| `include/aegis_proto.h` | 32-byte RPC frame header, opcodes, packed request/response payload structs |
| `include/aegis_net.h` | Socket connect/listen, `net_send_all`, `net_recv_all`, `net_send_frame`, `net_recv_frame` |
| `include/aegis_crc32.h` & `src/common/crc32.c` | Table-driven IEEE 802.3 CRC32 computation |
| `include/aegis_log.h` & `src/common/log.c` | Thread-safe mutex-locked logger (`DEBUG`, `INFO`, `WARN`, `ERR`) with timestamps |
| `include/aegis_threadpool.h` & `src/common/threadpool.c` | Bounded ring-buffer `pthread` worker pool + graceful shutdown |
| `src/common/net.c` | POSIX TCP helpers (`SO_REUSEADDR`, `TCP_NODELAY`, `SO_RCVTIMEO`/`SO_SNDTIMEO`, `EINTR` retry) |
| `src/common/codec.c` | Network byte order (`hton`/`ntoh`) header packing/unpacking & magic/CRC validation |
| `tests/unit/test_common.c` | Unit tests for codec, CRC32, threadpool concurrency, and localhost TCP echo |

---

## 2. Core APIs You Must Expose

```c
/* net.h */
int net_listen(const char *bind_ip, uint16_t port, int backlog);
int net_connect(const char *host, uint16_t port, int timeout_ms);
int net_send_all(int fd, const void *buf, size_t len);
int net_recv_all(int fd, void *buf, size_t len);
int net_send_frame(int fd, uint8_t msg_type, uint64_t req_id, int32_t status, const void *payload, uint32_t len);
int net_recv_frame(int fd, aegis_proto_hdr_t *hdr_out, void **payload_out, uint32_t max_payload);

/* threadpool.h */
aegis_pool_t *pool_create(size_t num_threads, size_t queue_cap);
int           pool_submit(aegis_pool_t *pool, void (*fn)(void *), void *arg);
void          pool_destroy(aegis_pool_t *pool); /* drains queue & joins threads */
```

---

## 3. Day-by-Day Execution Checklist

- **Day 1 AM:** Lead the 2-hour team header review and merge `include/*.h` into `main`.
- **Day 1 PM:** Implement `crc32.c`, `log.c`, `codec.c`, and `threadpool.c`.
- **Day 2 (Target 14:00 Merge!):** Finish `net.c` + `tests/unit/test_common.c` (with ASan leak check) and merge `libaegis_common.a` so P2–P7 link directly to real networking.
- **Day 3:** Pair with P2/P3/P7 during Milestone 1 socket integration; add TCP keepalive or `MSG_NOSIGNAL` fixes if broken-pipe edge cases appear.
- **Day 4:** Benchmark raw RPC round-trip latency and chunk streaming throughput (`MB/s`); verify zero `SIGPIPE` crashes when P5/P7 kill containers mid-transfer.
- **Day 5:** Final Valgrind pass on `libaegis_common.a`; complete **Slides 2–3**; rehearse.

---

## 4. Required Unit Tests (`tests/unit/test_common.c`)

1. `test_crc32_known_vectors`: Verify standard `"123456789"` -> `0xCBF43926` + single-bit flip detection.
2. `test_codec_roundtrip`: Pack/unpack `aegis_proto_hdr_t`, verify magic/CRC rejection on corrupted header bytes.
3. `test_threadpool_stress`: Submit 10,000 tasks incrementing atomic/mutex counter across 8 threads, verify exact count on `pool_destroy`.
4. `test_net_frame_roundtrip_and_timeout`: Localhost socket pair transferring 1 MiB frame + verifying `SO_RCVTIMEO` returns cleanly on stalled peer.

---

## 5. Presentation Slides Owned (Slides 2–3)

- **Slide 2 — Communication Architecture:** Why binary TCP over HTTP/JSON in C; 32-byte frame layout diagram; `SIGPIPE` / timeout / endianness safety.
- **Slide 3 — Concurrency & Integrity:** Ring-buffer `pthread` worker pool design + CRC32 verification benchmark (`MB/s` throughput).
