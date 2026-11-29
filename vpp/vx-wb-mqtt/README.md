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

```sh
cmake -S vpp/vx-wb-mqtt -B build/wb-vpp \
  -DCMAKE_BUILD_TYPE=Release \
  -DVX_AHU_GENERATED_ABI_HEADER=/path/to/vx_ahu_project/migration/abi/generated/vx_ahu_abi.h
cmake --build build/wb-vpp --parallel 2
ctest --test-dir build/wb-vpp --output-on-failure --no-tests=error
```

The build produces the native `vx-wb-mqtt.so` module, image and program-location
libraries, and host tests. Runtime discovers the module through its native plugin
loader. The module requires the VX batch, completed-scan and program-location
hooks, binds the loaded program's output image and validates its located addresses.
The boot image can be smaller because it belongs to no loaded program.

This module registers a software STOP interlock and refuses scan start and I/O
hooks until a future integration connects an authenticated supervisor. The host
test loads the module dynamically and exercises the SDK callbacks, including
rejection of a missing feature, an incomplete image and a missing IEC address.
An installable VPP requires the supervisor handshake, output queue, managed
lifecycle and package provenance, followed by WB8.5 tests.
