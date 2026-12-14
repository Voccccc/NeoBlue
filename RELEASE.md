# NeoBlue 2.2.0 Sleepwalker

Both named profiles now use the pregame-reviewed repertoire and the statistical book. Most Faithful enables three reconstructed chip extensions, restores legal continuations and can forecast an opponent reply below the automatic-play threshold. Custom retains its original defaults. The live GUI clock fix from 2.1.1 is included.

[Benchmark comparison](BENCHMARKS.md#sleepwalker-220) · [Search memory](MEMORY.md) · [Chip and host experiments](FORCED.md) · [IBM predictions](SEARCH-STARTS.md)

## Release names

NeoBlue is the engine name. Samsara is the name of the 1.0 release, which preserves the pre-audit baseline. Sleepwalker is the name of the 2.0 release series.

Sleepwalker 2.0.1 applies GPL-3.0-only to the project code. The GitHub release includes the corresponding source and the Windows package. [License](LICENSE)

NeoBlue is a clean-room C++ reconstruction of IBM’s 1997 Deep Blue. The release includes the UCI engine, a standalone functional ASIC emulator, and a research CLI for evidence-constrained calibration. The default retains the pre-2.0 chess behavior. The historically reconstructed host, virtual SP cluster, match controller and candidate profiles are opt-in.

## Windows and GUI setup

Sleepwalker 2.0.2 added the **Profile** dropdown to NeoBlue's UCI options, and 2.1.0 renamed its entries. The dropdown lists **Closest Parity**, **Most Faithful**, and **Custom**; the earlier names (Compatibility, Historical Match, Reconstructed Analysis) remain accepted as aliases. [Profile behavior](README.md#engine-profiles)

Extract the Windows x64 package, retain the data directory beside the executable, and register neoblue.exe as a UCI engine in your chess GUI. The engine starts in Mode 1997 with the period book enabled. The two named presets look beside the executable first. In Custom, use absolute paths if your GUI sets a different working directory.

For the reconstructed architecture, enable Reconstructed Host, Chip Evaluation and Cluster Simulation. Use Deterministic virtual scheduling for reproducible work or Async with a fixed Cluster Seed for reproducible variations in service time. Most Faithful (alias Historical Match) enables the persistent match controller in Mode 1997. The standalone neoblue-asic executable exposes the lower-tree protocol for research.

## Build and test

CMake 3.16 and a C++17 compiler are required. The tests with historical fixtures use Python 3 and python-chess. The archived release results used Python 3.12 and chess 1.11.2.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure
    cmake --install build --config Release --prefix release

The 2.2.0 Windows x64 build passed 23/23 CTest cases. Linux has not been retested for 2.2.0.

## Research CLI

From the checkout, run tools/research.py. In the installed package, run research/research.py. The profile subcommand selects current GUI presets by name. Pass --file data/neoblue-2.0-profiles.json to reproduce archived settings.

    python -m pip install python-chess==1.999
    python tools/research.py profile --help
    python tools/research.py profile reconstructed-prior
    python tools/research.py calibrate neoblue.exe --visits 80000 --deep-visits 1600000 --holdout-deep-visits 5500000 --jobs 4 --output calibration.json.gz

All calibration calls disable opening books, preserve the full positions' move histories, and use fixed node or iteration budgets. They read archival moves only in the benchmark process for scoring and comparison. NeoBlue's executable does not read the archival data. See [the calibration report](MILESTONE-8.md) for evidence, loss terms, profile selection and limitations.
