# Fastest Attempt Plugin for RallySimFans RBR

[Русская версия](README.ru.md)

A Windows plugin for Richard Burns Rally that uploads personal bests from RallySimFans **Time Trial (Hotlap Rank)**. It checks the mode at the start and finish, verifies that the car and stage match, and uploads the replay only when the time improves on the saved best for that installation, car, and stage.

## Installation

1. Download `Fastest-Attempt-Plugin.dll` from [GitHub Releases](https://github.com/artyom0241/Fastest-Attempt-Plugin/releases/latest).
2. Close RBR and copy the DLL into the game's `Plugins` folder.
3. Start RBR and finish a run in **Time Trial (Hotlap Rank)** with the upload server available. Uploads are enabled by default on a fresh installation.

Open **Options → Plugins → Fastest Attempt Plugin** to change **Upload hotlaps**. Use the left or right arrow or Enter to select a setting. Move down to **Save** and press Enter to apply it and keep it across restarts. The plugin displays **Saved.** after writing the setting.

When updating, replace the DLL and keep `Fastest-Attempt-Plugin.ini`. If you are upgrading from the early `HotlapUploader.dll` build, remove that DLL from `Plugins` and rename `HotlapUploader.ini` to `Fastest-Attempt-Plugin.ini` to keep your setting.

The DLL supports a specific build of RBR SSE and `rsfdata/RallySimFans.hu.dll`. See [plugin.cpp](src/plugin.cpp) for the binary hashes and offsets. If an RSF update changes the DLL, capture pauses until support for the new build is verified. Startup and upload events are recorded in `Plugins\Fastest-Attempt-Plugin.log`.

## Build from source

Install Visual Studio 2022 Build Tools with the MSVC x86 compiler and the Windows SDK. Run `build.cmd` to produce `build\Fastest-Attempt-Plugin.dll`.

## Upload server

The plugin reads its endpoint from `Plugins\Fastest-Attempt-Plugin.ini` when RBR starts. On first run, it adds this default if the setting is missing.

```ini
[Fastest-Attempt-Plugin]
Endpoint=http://localhost:3000/api/hotlap
```

For a shared leaderboard, set `Endpoint` to the full upload URL, such as `https://rally.example.com/api/hotlap`, and restart RBR. The plugin appends `/check` when checking a personal best. An invalid URL pauses uploads and leaves the replays in the queue. After you correct the endpoint and restart RBR, the queue uses the configured address.

The plugin sends the RSF stage ID and the active car's `RSFCarID`. It converts the RBR finish time plus the RSF time penalty to milliseconds. RSF saves the `.rpl` replay and a matching `.ini` file, which helps RSF play the replay on another installation. Network requests run on a separate thread.

The name in the leaderboard comes from the RBR profile. The plugin automatically creates a persistent installation ID in `Fastest-Attempt-Plugin.ini` to group personal bests. Each fresh installation gets its own ID. Keeping the INI preserves that ID across restarts and DLL updates.

If uploads are disabled or the server is unavailable, saved attempts wait in `Plugins\Fastest-Attempt-Plugin-outbox`. Attempts that receive a permanent API error are marked `.held`. Queued files from the older Telegram-token version are kept on disk.

See [Best-Attempt-Lap-Logging-System](https://github.com/artyom0241/Best-Attempt-Lap-Logging-System) for server and Telegram setup.

## Verify in RBR

Enable uploads and finish three Hotlap Rank attempts on the same stage in the same car. Make the second attempt slower and the third faster than the first. The leaderboard should show the fastest time, and the server should keep its matching replay. To check the mode and finish filters, drive the same stage in Practice and restart an unfinished Hotlap Rank attempt. The upload queue should contain only completed Hotlap Rank attempts.
