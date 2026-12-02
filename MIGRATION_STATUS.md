# LOCUS repository migration

Source baseline: `1c2add18846405f561b157a9160f7f9ec83b8445`.
Recovery branch: `migration/baseline-1c2add18`.
Shared SDK pin in both consumers: `438b4162a03ba2afc74cd6102611d1a32be91d37`.

- Converter and Online retain filtered Git history from the baseline.
- LOCUS builds the SDK, native game and online client. Direct OSU and OSZ
  import creates empty timing drafts. LOCUS Pack, chart, replay and HTTP
  formats are unchanged by the split.
- LOCUS-Converter builds a desktop preview and headless CLI with the
  original generator and existing native pack writer.
- LOCUS-Online owns deployment and server CI. Existing Windows and WSL
  checkouts can follow its migration procedure without changing the
  existing private data root or Compose project identities.

The W7–W12 manual acceptance gate remains open. See `docs/ACCEPTANCE.md`.

The portable round-trip converts an original multi-tempo OSZ, installs the
pack with the game library, loads the chart for play and editing, and verifies
a client replay using the Online worker. The full product workflow and
Windows/WSL migration commands are documented in LOCUS-Online.
