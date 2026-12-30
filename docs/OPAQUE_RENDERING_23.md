# Diagnose expensive opaque surfaces

Fix the view and examine the opaque GPU scope. Check the actual material mode before comparing two draws. Alpha cutouts must preserve coverage in depth and shadow passes. Grouping also depends on geometry, bindings and orientation.

Compare CPU submission and GPU duration at two resolutions with identical visibility. A cost that rises with pixel count suggests checking receiver shading and texture sampling. A high draw count alone cannot establish the bottleneck. Follow the [measurement procedure](WHOLE_ENGINE_PERFORMANCE.md).
