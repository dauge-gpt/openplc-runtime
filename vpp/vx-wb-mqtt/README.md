# Wirenboard MQTT VPP

This directory contains the native image adapters for the `vx-wb8-mqtt`
target. The output adapter copies generated IEC-owned process outputs and service
mailbox under the OpenPLC SDK image lock. It validates the snapshot after
unlocking and exposes only a newer completed scan with valid values and event
metadata. Capture does not consume the IEC event queue. The transport and host
journal remain responsible for durable event acknowledgement and preserving
events independently of output coalescing.

`vx_wb_output_bind()` takes the SDK `set_image_sizes` values and copies only
the SDK fields it needs. The adapter expects a completed IEC-frame callback.
The general Runtime `cycle_end()` also runs when an overrun frame is retired
before the task finishes and when Runtime forces the outputs to zero on
shutdown. The authenticated supervisor must revoke the output permit on
shutdown or fault. Detach the adapter before releasing SDK image tables.

The input adapter uses the reviewed AHU batch validator for every process
input and host-owned mailbox field. The IPC worker prepares the complete SDK
write list after authentication and protocol validation. The scan thread
inserts its own local monotonic time and calls the Runtime reserve callback
once. A rejected prepared image leaves the previous image intact. Share
prepared buffers between these threads with an exclusive ownership handoff.

At program startup the batch owner can require the Runtime program-location
hook. `vx_wb_program_validate_locations()` checks that every generated
address is declared exactly once as a configuration global in the loaded
STruC++ program. A backing image cell can exist without a matching IEC
declaration. This check uses the compiler's descriptors, which report area,
storage width, address and configuration scope. Verification of same-width
source types such as REAL and UDINT belongs to the IEC compiler/build step.

## Build and test

Use the ABI sources from AHU PR #41 revision
`2f813e9c73add7d46d9d6f328cff71bbcc42adda` or a later reviewed revision
containing the same exact bytes. Configure verifies the SHA-256 of the header
and input validator copied into the build directory before compilation. The
generated semantic ABI digest is
`ab7dbceeb9a3dc85377bf99a8b277d76107025ceecaac5239fccfe8daa23840f`.
Regenerate and review the AHU contract there before advancing the downstream pin.

The I/O map is also a reviewed build input. CMake copies the exact bytes of
`VX_AHU_IO_MAP_FILE`, verifies its pinned SHA256, and compiles that measured
digest into HELLO. A full AHU checkout can use the sibling `data/io-map.json`
default; isolated/exported builds must pass its explicit path. A missing map or
even an additional newline fails configuration before a module can be built.

```sh
cmake -S vpp/vx-wb-mqtt -B build/wb-vpp \
  -DCMAKE_BUILD_TYPE=Release \
  -DVX_AHU_GENERATED_ABI_HEADER=/path/to/vx_ahu_project/migration/abi/generated/vx_ahu_abi.h \
  -DVX_AHU_IO_MAP_FILE=/path/to/vx_ahu_project/migration/data/io-map.json
cmake --build build/wb-vpp --parallel 2
ctest --test-dir build/wb-vpp --output-on-failure --no-tests=error
```

The build produces the native `vx-wb-mqtt.so` module, image and program-location
libraries, and host tests. Runtime discovers the module through its native plugin
loader. The module requires the VX batch, completed-scan and program-location
hooks, binds the loaded program's output image and validates its located addresses.
The boot image can be smaller because it belongs to no loaded program.

## G1 isolated simulation session

`plc_main --vx-g1-simulation` keeps cold boot STOPPED and permits an explicit
START to load the test program. Before creating its scan thread the core
requires exactly one initialized native VX provider, all three feature hooks,
the complete program location map and the software switch in RUN. The switch
can wait for at most two seconds during this load. A missing or failed module
cannot start the program. The ordinary `--vx-managed-boot` remains fully locked;
G1 is an explicit test mode, not the M03 managed lifecycle implementation.

The VPP reports STOP in `init()`. Only a loaded program with a nonempty SDK
`program_md5` can create its IPC worker. Configure the child process with:

| Environment variable | Value |
|---|---|
| `VX_G1_IPC_PATH` | Absolute Unix seqpacket socket path, owned by the same UID, mode 0600 |
| `VX_G1_SUPERVISOR_PID` | Exact supervisor PID; UID/GID and `/proc/PID/cgroup` must also match |
| `VX_G1_BOOT_ID`, `VX_G1_SESSION_ID` | Canonical lower-case UUIDs generated for this run |
| `VX_G1_EPOCH` | Decimal uint32 binding epoch |

Without IPC configuration the module remains inert in STOP. Partial configuration
fails init. The worker sends HELLO with the compiled Runtime SHA, plugin ABI
`vx.wb.g1/1`, feature mask 7, exact map SHA256, application ABI SHA256 and the
SDK's actual loaded-program MD5. The supervisor checks the actual program
artifact separately; MD5 here identifies the SDK program and is not a security
signature. An exported source build must pass `-DVX_G1_RUNTIME_SHA=<full SHA>`;
a Git checkout reads its commit at configure time.

ACCEPT must echo all identities, set `run_permit=true` and keep
`physical_output_permit=false`. ACCEPT alone never opens the switch. The next
complete INPUT_FRAME must match the epoch, declare simulation and include every
host field except the locally sampled monotonic clock. Wire values are tuples
`[field_index, type_enum, unsigned_bits_as_decimal_string]`, preserving REAL
bits exactly. The envelope is protocol 1, type, boot_id, session_id, epoch,
monotonically contiguous decimal-string seq, payload. Input payload contains
produced_mono_ms, ttl_ms=100, frame_id and values. Unknown/duplicate keys, replay,
invalid UTF-8, escaped NUL, mismatched identities and incomplete images fault.

Four preallocated SPSC slots transfer prepared inputs and completed outputs
between worker and scan. Scan hooks perform no parsing, allocation or socket
operations. At each scan, the input hook takes the newest completely published
value snapshot and releases superseded snapshots after copying. This G1 policy
rejects nonzero `host_edge_count`, `host_command_op` and `host_command_seq`
before publication, so queued edges or commands cannot be superseded.
It preserves the original production timestamp and the 100 ms deadline.
Full queues still fault; completed outputs,
events and command results are never coalesced.
OUTPUT_FRAME acknowledges the IEC mailbox's consumed frame only after a
completed scan; it contains scan_seq, consumed_frame_id, produced_mono_ms,
physical_output_permit=false and every IEC-owned value. A stale input (100 ms),
connection loss, malformed packet or callback fault closes STOP and requests
Runtime stop. A new init/connection/handshake is required; there is no reconnect
that restores a prior permit. `stop_loop()` and `cleanup()` join the worker.

CTest includes separate strict codec, deterministic input freshness and real
seqpacket worker tests in addition to image/SDK tests. The input test covers a
75 ms startup backlog at a 20 ms producer/scan period, an expired older image
with a fresh newest image, the unchanged expiry boundary and queue overflow.
The worker test covers a REAL -40 input, completed-output ACK,
identity and permit mismatch, duplicate keys, future timestamps, missing values,
NaN, replay, disconnect and expiry. This is bounded prototype evidence; WB8.5
runtime/simulator evidence, production supervision, persistent event ACK and
installation qualification remain separate acceptance steps.
