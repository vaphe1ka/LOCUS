# LOCUS repository migration

Source baseline: `1c2add18846405f561b157a9160f7f9ec83b8445`.
Recovery branch: `migration/baseline-1c2add18`.

Consumers build the SDK directly from `sdk/CMakeLists.txt` at a fixed
LOCUS commit, with a source-directory override for sibling checkouts.
The SDK provides the shared gameplay model and native pack codec. OSU/OSZ
I/O and CPU-only audio decoding are optional SDK targets.

The game still builds its existing importer during this step. Removal
follows verification of the converter and server in their new repositories.
The W7–W12 manual acceptance gate remains open.
