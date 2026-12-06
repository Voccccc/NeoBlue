# Milestone 6 virtual RS/6000 SP cluster

Choose **Cluster Simulation → Deterministic** in UCI to model the 1997 machine. It enables the reconstructed host search and functional ASIC. The model has one master and 29 workers, each with two MCA cards of eight logical chips. It uses the engine's single search thread. The UCI hash budget is divided across logical nodes, subject to a 1 MiB minimum per active node. **Async** uses seed-controlled variation in command, chip and network service times. A fixed depth, visit limit or virtual budget and a fixed seed make a run reproducible. **Off** keeps the previous execution path, including Mode=Unrestricted and the regular Threads option.

    setoption name Cluster Simulation value Deterministic
    setoption name Cluster Telemetry value true
    setoption name OwnBook value false
    position startpos
    go depth 6 nodes 5000000

The master verifies the leading move before dispatching root siblings. At eligible interior nodes it distributes independent scouts. An interior worker can eliminate a candidate using a valid bound, or return a challenger for the master to verify with its own extension logic. Workers track the last bound received and may begin a queued job while an earlier result is in transit. They carry at most one job on deck. The master can discard speculative results and imports only completed expensive chip entries from returned tasks. An oversized software task goes back to the master for another search. Chip commands at the historical 8,000-position cap return no bound and the host redistributes that search into software. [Deep Blue §§6.1–6.3](https://www.sjeng.org/ftp/deepblue.pdf#page=16)

Within a worker, independent null-window edge tests can occupy separate lanes. The simulator models per-card command and result-read contention, periodic status polling, and cancellation of redundant chip probes. It approximates ASIC result-service cost at the polling boundary and has no cycle-level model of uploading a configuration. A configurable mix of quiet and forcing operation rates converts modeled chip work to virtual nanoseconds. The rate proxy uses check status, extension events and slow evaluation counts. These counters characterize reconstructed chip workload. IBM's original per-position operation counts and mapping from board characteristics to hardware speed remain unrecovered. [IBM's Deep Blue Chess Grandmaster Chips](https://s3data.computerhistory.org/chess/ibms-deep-blue-chess-grandmaster-chips.hsu-fh.1999.ieee.062303055.pdf#page=3)

| UCI option | Default | Meaning |
|---|---:|---|
| Cluster Warmup / Split Ply | 5 / 4 | Finish warm-up iterations on node 0. Limit ordinary interior splitting to the configured software ply, or the available host depth if shallower. |
| Cluster Probe Width | 2 | Run independent chip window edges concurrently. Width 1 issues one at a time. |
| Cluster Worker Visits | 60,000 | Return an oversized remote software job to the master. Zero disables this reconstructed limit. |
| Cluster Quiet Rate / Forcing Rate | 2,500,000 / 2,000,000 | Virtual chip positions per second. |
| Cluster Network us / Poll us | 35 / 4 | One-way link delay and polling interval in microseconds. |
| Cluster Bus ns / Host Visit ns | 2,000 / 8,000 | Per-card transfer and modeled software visit costs. |
| Cluster Seed / Jitter | 1997 / 20 | Async seed and upper percentage variation over nominal service times. |
| Cluster Budget ms | 0 | Optional virtual time limit, checked at the next master search or delivery boundary. Zero disables it. |
| Cluster Telemetry | false | Include 30 node rows and 480 lane rows after the summary. |

The simulator also uses an estimated 500 μs first-upload cost per active node and a 2.5 μs master or worker message handling cost. The warm-up count, split heuristics, software job limit and service times are reconstructed defaults. The legacy policy measured below approximates late-high and offset scheduling with scouts. Both policies run one active worker split at a time and drain active worker computations after master cancellation. On-deck work can be dropped before it runs. ASIC cancellation is modeled at the command level. Eager physical probe computation can still consume CPU visits before a virtual cancellation arrives. Master-visible time is event-driven and can overshoot a virtual budget by one committed operation and cancellation drain. Regular GUI clocks, pondering and manual stop keep their wall-clock UCI behavior.

The final sp_summary reports virtual elapsed time, an event digest, split classes, traffic, bound publications, returns, and chip disposition. With Diagnostics enabled, summaries also appear at each completed iteration. sp_node gives virtual host, wait and bus time plus queue and polling activity. sp_chip gives assignments, cancellations, aborted jobs, occupancy, queue time and estimated executed positions. UCI nodes, nps and time continue to describe the physical emulation run.

## Historical search job policy

The cluster defaults to **Cluster Search Policy = Historical** when **Cluster Simulation** is enabled. The **Legacy** setting selects the scout-based policy measured below. The historical policy keeps existing warm-up, worker and chip visit limits, and virtual service times.

| Search situation | Work launched |
|---|---|
| Type 1 principal variation | The first move is searched on the master. Full-depth offset tests for its alternatives gather extension evidence, with eligible pass probes in the same worker wave. Normal candidate scouts still use the node's search window. |
| Type 2 first move fails high | The cutoff starts a wave of reduced-depth offsets and eligible pass probes. A completed alternative can affect the extension grade. |
| Type 2 later move fails high | Workers scout siblings after the first move. The master verifies a possible cutoff and then issues the reduced-depth evidence wave. |
| Expected Type 3 all-fail-low | The worker wave starts with all moves, including the first. A challenge goes back to the master. |
| Wide ASIC window | Separate logical chips probe independent thresholds. The host intersects the returned bounds and keeps a witness from the strongest completed lower bound. Contradictory thresholds return to software. |

The all-fail-low prediction uses inherited search-node roles and can be wrong. Threat probes model a hypothetical pass and require recent forcing play outside check. Main-search bounds come from normal move searches. Evidence jobs neither update main-search transpositions nor generate further extension credit on their own. Offset depth, window width, worker budgets and how waves are separated are reconstructed. This still models one active master split, with eager software evaluation of logical worker events. [IBM parallel search, §6.1](https://www.sjeng.org/ftp/deepblue.pdf#page=16)

UCI `sp_summary` reports workers' started and completed job counts by type, mixed evidence batches, early and late fail-high batches, expected all-fail-low splits and parallel ASIC window waves. These are simulated job counts. IBM's logs do not identify the exact job type or bound for every worker event.

## Validation

The paired benchmark replayed full move histories for the forcing Game 2 move 37 and quieter Game 5 move 11. It used a ceiling of iteration 6 and 1.5 million physical visits. Cluster runs used a four-iteration warm-up to exercise the scheduler in both positions. The serial and instrumentation-only profiles searched with the same 2 MiB host hash, width 1, and no virtual worker splits. Their moves, scores, PVs and visited counts matched exactly. Each profile ran twice. The benchmarks measured wall time with detailed telemetry disabled.

| Position | Virtual time, serial instrumentation / cluster | Wall time, serial / instrumentation / cluster | Last complete cluster iteration |
|---|---:|---:|---:|
| Game 2 move 37 | 382 / 280 ms | 7.07 / 7.34 / 12.22 s | 6 |
| Game 5 move 11 | 686 / 432 ms | 17.21 / 17.75 / 18.46 s | 5 |

The virtual values cover the work done under each profile's limit. Game 5 reached its cap during iteration 6. On this Windows machine, timing instrumentation alone added about 3–4% in these runs. Full scheduling also changes search work. Game 2 took 1,376,034 physical visits with the cluster and 900,852 with serial search, with the same completed move and PV. The model used 29 workers and 317 distinct chip lanes on that position. The runtime ratios depend on the workload and host environment.

At Game 2 iteration 6, NeoBlue reached three host plies and 25 main combined plies. IBM's Junior report gives five host plies and an estimated combined range of 11–21. Both profiles selected g4 where Deep Blue played Be4. At Game 5 move 11 the cluster returned Qd4 where Deep Blue played h5. An additional Game 5 run with the default five-iteration warm-up exhausted eight million visits during iteration 6. It registered 247 chip-to-software returns and 26 oversized worker returns. The cluster's scheduling and visit amplification still limit its ability to reproduce the published search structure. Neither case provides a historical per-chip trace or a basis for equating estimated cluster throughput with IBM's measurements. [Published Junior search depths](https://cdn.aaai.org/Symposia/Spring/1999/SS-99-07/SS99-07-004.pdf)

With the option off, the updated executable reproduced all 260 frozen Milestone 5 depth-3 replay records, including score, PV and software visits. Both defaults matched 97 historical moves. All 16 Windows CTest checks passed. The Linux build remains unverified.

    python tests/sp_benchmark.py neoblue.exe --visits 1500000 --warmup 4 --repeats 2 --output sp-report.json
    python tests/sp_benchmark.py neoblue.exe --games 5 --profiles cluster --visits 8000000 --repeats 1

[Benchmark data](data/milestone-6-cluster.json.gz)
