---
{
  "schema_version": 1,
  "id": "ohos-nonblocking-fifo-short-write-eagain",
  "title": "Handle non-blocking short writes and EAGAIN on OHOS FIFOs",
  "topic_key": "ipc.ohos-nonblocking-fifo-short-write-eagain",
  "area": "ipc",
  "scope": "common",
  "frameworks": [],
  "summary": "Write large frames to an OHOS FIFO in bounded slices using a loop that advances by the returned byte count and yields on EAGAIN/EWOULDBLOCK, instead of issuing one blocking write call.",
  "when_to_use": "Sending a payload larger than ~64 KB (such as a pasted image or base64 attachment frame) through an OHOS FIFO silently truncates the frame and permanently stalls a line-delimited reader.",
  "applicability": "OH processes relaying IPC streams over named pipes (FIFOs) on PC or tablet, especially Node/native relays forwarding large desktop clipboard or file payloads over stdin/FIFO.",
  "keywords": [
    "FIFO",
    "named pipe",
    "short write",
    "EAGAIN",
    "EWOULDBLOCK",
    "64KB",
    "fs.writeSync",
    "stdin stalled",
    "readline",
    "frame truncation",
    "IPC relay"
  ],
  "related": [
    "utf8-command-payload-transport",
    "electron-ohos-renderer-subprocess-main-proxy"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Handle non-blocking short writes and EAGAIN on OHOS FIFOs

## When to use

Sending a payload larger than ~64 KB (such as a pasted image or base64 attachment frame) through an OHOS FIFO silently truncates the frame and permanently stalls a line-delimited reader.

## Recommended approach

Write large frames to an OHOS FIFO in bounded slices using a loop that advances by the returned byte count and yields on EAGAIN/EWOULDBLOCK, instead of issuing one blocking write call.

## Implementation steps

1. Never assume a single write/fs.writeSync call writes the entire buffer to an OHOS FIFO; always inspect the returned byte count.
2. Write in bounded slices (for example 32 KB, below the 64 KB pipe buffer) inside a loop that advances the offset by the actual bytes written.
3. Catch EAGAIN and EWOULDBLOCK, yield briefly (for example 5 ms on the event loop) so the consumer can drain the pipe, and enforce a bounded stall timeout (for example 60 s) to surface dead consumers explicitly.
4. Guard timer-driven relay pumps with a busy flag so asynchronous EAGAIN retries cannot interleave overlapping frames.
5. Accumulate incoming relay files in a raw Buffer, advance by the actual readSync count, and split on byte 0x0a before decoding UTF-8 or base64 so multi-byte characters are not cut across chunk boundaries.

## Conditions and alternatives

If the transport does not require a POSIX FIFO fd0, consider a length-prefixed Unix domain socket or chunked file transfer. When rotating backing relay files, only truncate after confirming the reader has caught up and is not mid-frame.

## Common mistakes

Ignoring the return value of fs.writeSync(fd, buf). Letting a 40 ms setInterval start a second write tick while a large frame is awaiting EAGAIN backoff. Decoding fixed-size read chunks to UTF-8 strings before finding line delimiters.

## Check it works

Send 128 KB, 512 KB and 2 MB newline-delimited frames through the FIFO to a readline consumer; verify every byte arrives intact, subsequent small RPC frames continue immediately, and a paused consumer triggers the stall timeout rather than hanging silently.
