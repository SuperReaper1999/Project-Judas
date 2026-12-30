# Investigate distant groups

Run `python3 tools/benchmarks/prepare_distant_groups.py --help` from a checkout to see the input and output paths. Use a fresh destination. Keep the same camera route when comparing variants.

Check bounds in the approaching view and at the far edge. Compare instance counts, geometry selection and submissions. Distinct bindings or geometry can split a group. Check shadow silhouettes separately. Grouping distant visuals does not merge their physical bodies. See [submission](RENDERER_V2.md).
