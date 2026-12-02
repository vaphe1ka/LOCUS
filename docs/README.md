# LOCUS documentation

The project is pre-release. Runtime source, serializers, migrations and
production tests are authoritative if a description disagrees with them.
Update the corresponding contracts and examples in the same commit when
behavior or a format changes. Record incompatible format changes explicitly.

| Topic | Document |
| --- | --- |
| Run, build, controls and permissions | [Project README](../README.md) |
| Gameplay, mapping and presentation | [Game design](GDD.md) |
| Source/module ownership, data flow and build targets | [Architecture](ARCHITECTURE.md) |
| Native UI, focus and canvas ownership | [UI architecture](UI_RML_MIGRATION.md) |
| Worker scheduling, memory, catalog and file transactions | [Runtime performance](RUNTIME_PERFORMANCE.md) |
| Input/audio time and calibration | [Timing contract](TIMING_CONTRACT.md) |
| Chart JSON v4 | [Chart format](CHART_FORMAT.md) |
| Song Sets, manifest v2, packages, taiko conversion, recovery | [Song Sets](SONG_SETS.md) |
| Local settings v3, skins v3 and version index | [Local data](LOCAL_DATA.md) |
| Local results v3 and LOCREP04 | [Results](RESULTS.md) |
| Physical difficulty V7 | [Difficulty](CHART_DIFFICULTY.md) |
| PP V4, local profile and global ranking V1 | [Performance](PERFORMANCE.md) |
| Online ownership, security boundaries and native flow | [Online architecture](ONLINE_ARCHITECTURE.md) |
| HTTP request/response definitions | [OpenAPI](../protocol/openapi.yaml) |
| Backend deployment and operator commands | [Server](../server/README.md) |
| Disposable private end-to-end playtest | [Development stand](../infra/dev/README.md) |
| Provider, blobs, isolated execution | [Identity](../infra/identity/README.md), [storage](../infra/storage/README.md), [worker isolation](../infra/worker/README.md) |
| Portable worker protocol 1 | [Worker](../workers/README.md) |
| Product priorities | [Roadmap](ROADMAP.md) |
| Open engineering defects and CI | [Engineering status](REFACTORING_PLAN.md) |
| Full first-release acceptance (offline + W7–W12) | [Acceptance](ACCEPTANCE.md) |
| Real-device and release checks | [Windows acceptance](WINDOWS_ACCEPTANCE.md) |
| Non-runtime UI design reference | [Nightbloom](../design/ui/v2/README.md), [brand](../design/ui/v1/README.md) |

Use Git history for completed audit tasks and superseded design decisions.
Do not duplicate the active backlog in architecture documents or treat
planned public services as deployed. The offline game remains independent
of online infrastructure.
