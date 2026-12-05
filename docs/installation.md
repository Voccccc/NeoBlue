# GUI installation

NeoBlue is a UCI executable, so any GUI with UCI-engine support can launch it.

## Arena (Windows)

1. Build with the Windows commands in the root README or use `neoblue.exe`.
2. Keep the bundled `data` folder beside the executable's working directory (or configure `BookFile` to an absolute path), then start Arena and choose **Engines → Install New Engine**.
3. Browse to `neoblue.exe`, select **UCI** when asked, and accept the engine name.
4. In engine configuration, set threads/hash/mode if desired. For reproducibility, choose `Deterministic`, `Threads=1` and a fixed node limit.

## Cute Chess

Open **Engines → Manage Engines → Add**, select the binary, choose **UCI**, then use it in a game or tournament. Keep `data/period-repertoire.book` in the engine's working directory (or set `BookFile` to an absolute path). For Linux, make sure the CMake output is executable (`chmod +x build/neoblue`).

## Other GUIs

In Fritz, Banksia GUI, Scid vs. PC or another UCI GUI, add the executable as a new UCI engine. Keep any optional `BookFile` at a stable absolute path. Do not configure the original Deep Blue name as if this were IBM's original executable: this is an independent historical reconstruction.
