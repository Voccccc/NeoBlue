# Fidelity register

**Verified** denotes a behavior or configuration explicitly described by a primary source. **Reconstructed** denotes a clean-room implementation based on published behavior, with differences stated. **Speculative** denotes an unsupported numeric setting or mechanism kept visible as an approximation.

| Feature | Evidence classification | Implementation status |
|---|---|---|
| Curated, override and statistical opening layers | Verified | Reconstructed with an independent seed and importer. Statistical offsets apply once at the current root. Imported files include corpus checksums and reject games labeled Deep Blue, Deep Thought or NeoBlue. Original book and parameters unavailable. |
| Root-only evaluation generator and runtime material scaling | Verified | Reconstructed piece-placement image shared by the host and all probes. The root material adjustment and the separate leaf material phase are model choices. The diagnostic checksum covers the generated placement table. |
| Null-window ASIC, limited depth, host score recovery | Verified | Reconstructed as software probes and serial bisection. Match chip state and cycle behavior are open. |
| 32-ply hardware repetition, special generation and check modes | Verified | Reconstructed capture/promotion-only generation, selected check classes and legal-claim approximation. Optional opponent-hung extension is available for experiments. Its match enable bit and hung-piece detector remain uncertain. |
| Delayed extensions and dual credit | Verified | Reconstructs the published cash-in formula and charges both sides when credit buys depth. Normal host recaptures use the delayed-credit path. Offset probing, credit generation, influence and reuse remain incomplete or approximate. |
| 30 SP nodes, 480 ASICs and central control | Verified | CPU workers now receive the current root bound as completed candidates return. Dispatch and bound updates are observable. This is one centralized split point, without a virtual interconnect or interior chip queues. |
| Match reserve, fail-state panic and score drop | Verified in outline | Reserve size and polling details speculative. UCI pondering is a separate protocol behavior. |
| Original feature weights, repertoire choices and full clock trace | Unrecovered | No historical settings inferred from exact-move agreement. |

[Evidence and audit](RESEARCH.md) · [Detailed implementation notes](docs/fidelity.md)
