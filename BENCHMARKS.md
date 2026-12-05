# Historical reconstruction benchmarks

The tagged baseline recorded 97/260 rematch, 33/101 Junior, 106/287 Deep Blue I, and 38/89 prototype exact matches at completed depth 3, book off. The prototype had one incomplete position. The two Junior depth anchors completed iterations 5 and 4 respectively at five million software visits each. The published comparisons start at iteration 6.

Run `python tests/accuracy_benchmark.py ./neoblue.exe --reference-games --stride 1 --depths 3 --score-depth 3 --book-through 0 --trace-nodes 5000000 --output report.json` for the full software replay. Use `--compare` with a prior report from identical limits. Use `ctest --test-dir <build> --output-on-failure` for legality, protocol and search unit checks.

Report completed depths, candidate comparisons, independently sampled games and operation counts alongside exact moves. Keep clocks, historical chip positions and NeoBlue software visits distinct. [Benchmark guide](docs/accuracy.md)
