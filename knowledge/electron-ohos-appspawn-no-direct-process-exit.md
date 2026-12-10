---
{
  "schema_version": 1,
  "id": "electron-ohos-appspawn-no-direct-process-exit",
  "title": "Avoid direct process.exit() in appspawn-launched OH Electron children",
  "topic_key": "lifecycle.electron-ohos-appspawn-no-direct-process-exit",
  "area": "lifecycle",
  "scope": "framework-specific",
  "frameworks": [
    "electron"
  ],
  "summary": "In OHOS Electron 40+ appspawn-launched utility or child processes, replace direct process.exit() with setting process.exitCode, closing parentPort/IPC, and an unref'd SIGKILL fallback timer so appspawn_server does not abort with SIGABRT.",
  "when_to_use": "An Electron child or utility process launched through appspawn crashes with SIGABRT and faultlogger records 'Unexpected call: exit(0)' whenever JavaScript calls process.exit(0).",
  "applicability": "OHOS Electron 40+ child/utility processes spawned via appspawn (runArkProcess / WebChildProcess). Not needed on desktop Electron or non-appspawn processes; gate by process.platform === 'openharmony' and Electron major version >= 40.",
  "keywords": [
    "appspawn",
    "Unexpected call: exit(0)",
    "SIGABRT",
    "process.exit",
    "process.exitCode",
    "parentPort",
    "Electron 40",
    "utilityProcess",
    "faultlogger"
  ],
  "related": [
    "electron-ohos-close-reload-forced-exit",
    "electron-ohos-execpath-appspawn-fork",
    "electron-ohos-process-isolation"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Avoid direct process.exit() in appspawn-launched OH Electron children

## When to use

An Electron child or utility process launched through appspawn crashes with SIGABRT and faultlogger records 'Unexpected call: exit(0)' whenever JavaScript calls process.exit(0).

## Recommended approach

In OHOS Electron 40+ appspawn-launched utility or child processes, replace direct process.exit() with setting process.exitCode, closing parentPort/IPC, and an unref'd SIGKILL fallback timer so appspawn_server does not abort with SIGABRT.

## Implementation steps

1. Detect Electron >= 40 on OpenHarmony in the child/utility process bootstrap wrapper before user modules load.
2. Wrap or replace process.exit(code) so it sets process.exitCode = typeof code === 'number' ? code : 0 instead of calling native exit().
3. Close process.parentPort (if present) and call process.disconnect() (if process.connected) so active IPC handles stop keeping the Node event loop alive.
4. Schedule a short fallback timer (for example 3 s) that sends process.kill(process.pid, 'SIGKILL') if stray handles block graceful exit, and call timer.unref() so the timer itself does not delay clean exit.

## Conditions and alternatives

Natural event-loop exit works only if no stray ref'd sockets/timers stay open; the unref'd SIGKILL fallback prevents hung teardown while avoiding appspawn's exit(0) abort trap. Re-test whenever upgrading OHOS Electron or appspawn versions.

## Common mistakes

Leaving timer ref'd (forcing every shutdown to wait 3 seconds). Calling process.exit() from error handlers or CLI sub-modules inside a utilityProcess wrapper. Confusing an appspawn SIGABRT faultlog with a V8/native memory crash.

## Check it works

Trigger normal and error exits in a utility/child process on OHOS Electron 40+; inspect faultlogger and hilog to confirm no 'Unexpected call: exit(0)' SIGABRT occurs and no zombie child process lingers.
