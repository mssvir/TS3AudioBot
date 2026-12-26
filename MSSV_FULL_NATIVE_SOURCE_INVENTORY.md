# Full Native source-first inventory (R39)

Owner direction 2026-12-25: complete the C++ source conversion first, then qualify and release the fully native service. No hosted CI or production changes. Preserve existing .NET reference sources until equivalent C++ functionality, data compatibility, and rollback are established; removing or renaming files is not migration. The final deployed normal path must not use CLR/CoreCLR/dotnet or a managed worker. Reference test/conversion tooling may remain outside the deployable runtime until replacement.

Inventory is the complete tracked .cs list at 98f61592fbd7c03eceda43f41224b4963655d162 (392 paths; includes test and validation sources, not a percent-complete estimate). Existing native equivalents from previous stages are not reclassified here without path-level evidence. A row marked reference means retained for mapping/reconciliation, not necessarily unported. R39 adds a bounded C++20 parser and AST value model, with source tests porting the 17 managed quote vectors plus nested, tail, UTF-16 and limit cases. AstError rendering and dispatcher/rights/alias/lazy/evaluation behavior are not replaced; parser is not connected to the live daemon. Explicit limits: 16384 UTF-16 units, 64 levels, 1024 nodes; oversize inputs fail closed. Legacy parser tolerance for unclosed quotes/commands, root close and leading whitespace is retained. Build and execution pending, production unchanged.

Ordered remaining source work: command dispatch and matching/rights; full native configuration and resource resolution; playlists/history/storage migration; native application lifecycle and authenticated API; transport/audio integration; plugins and compatibility; native packaging and dependency closure. Keep current PR #18 and reconcile donor changes without unnecessary new branches. Only after source closure: execute isolated self-hosted parity, full integration, packaging and rollback gates, then approved release.

| C# reference | R39 disposition |
| --- | --- |
| `Plugins/AloneMode/Alone.cs` | R86 partial; native/include/mssv/ranking_policy.h numeric default-channel return decision; event subscription, WhoAmI and authorized move owner hookup pending |
| `Plugins/AutoChannel/AutoChannelCreator.cs` | R88 partial; native/include/mssv/ranking_auto_channel.h owned-tree discovery, bounded unique naming, two-free-channel reconciliation and safe empty-leaf removal proposals; authenticated ownership ledger, command execution and event scheduling pending |
| `Plugins/ChannelChecker/DeleteOldChannel.cs` | R87 partial; native/include/mssv/ranking_channel_visits.h visit/ignore JSON, bounded counting, paginated report and guarded marking proposals; durable storage, rights, complete observation evidence and live event/command integration pending |
| `Plugins/Cryptoz/DisplayCrypto.cs` | R89 partial; native/include/mssv/ranking_external_status.h asset requests, bounded display formatting, voter JSON and scoped vote-group reconciliation; credential migration, verified Steam identity mapping, SQLite compatibility, vote summary and live authorization pending |
| `Plugins/ExternalAPI/ChatGPT.cs` | R88 partial; native/include/mssv/native_plugin_chat.h bounded chat-completions JSON request/response and safe display; trusted key loading, approved HTTPS POST and command lifecycle pending |
| `Plugins/GameServer/Empyrion.cs` | R89 partial; native/include/mssv/ranking_external_status.h bounded BattleMetrics endpoint, response and channel naming; approved HTTP worker, CSV activity/vote data and event scheduling pending |
| `Plugins/Obsolete/AfkChecker/CheckAfk.cs` | R87 partial; native/include/mssv/ranking_moderation.h historic idle warning/move decisions with configured thresholds; polling, transport, notice/poke and cancellation hookup pending |
| `Plugins/Obsolete/BetterYouTube/BetterYT.cs` | R90 partial; native/include/mssv/native_legacy_media_plugins.h canonical link cleaning and existing native YouTube provider resolution/search; dedicated download-mode selection, worker and command registration pending |
| `Plugins/Obsolete/Controls/TSChannelCreator.cs` | R88 partial; native/include/mssv/ranking_auto_channel.h watched-channel bot navigation and validated user-channel spec; password, create response correlation, group grant and authorized command/event wiring pending |
| `Plugins/Obsolete/Core/CoreModule.cs` | R88 partial; native/include/mssv/ranking_channel_activity.h monotonic per-user/channel online-time accounting and top channel ordering; snapshot/event scheduling, report publication and live integration pending |
| `Plugins/Obsolete/KBDB/DB.cs` | R88 standalone source implementation; native/include/mssv/legacy_kb_db.h legacy JSON record load/add/update/delete, checked ID allocation and existing directory-relative atomic persistence; worker hookup, import qualification and compilation pending |
| `Plugins/Obsolete/NewUserCheck/Welcome.cs` | R89 partial; native/include/mssv/ranking_welcome.h validated newcomer eligibility, online user list, historical welcome and poke formatting; authorized send and event lifecycle pending |
| `Plugins/OnlineCounter/OnlineCount.cs` | R86 partial; native/include/mssv/ranking_online_counter.h shared unique-user and statistics state; R87 shares native/include/mssv/ranking_moderation.h username/move/admin policies; Unicode case parity, geolocation, events, alternate reset schedule and persistence pending |
| `Plugins/RankingSystem/AdminModule.cs` | R87 partial; native/include/mssv/ranking_moderation.h bounded username rules, monotonic move window, admin recipient and event-message policies; Unicode case parity, authorized actions and events pending |
| `Plugins/RankingSystem/AfkModule.cs` | R86 partial; native/include/mssv/ranking_policy.h midpoint-even idle classification, exclusions, daily warning acknowledgment and group action planning; localization, authorized live submission and snapshot acquisition pending |
| `Plugins/RankingSystem/Constants.cs` | R85 source implementation complete standalone; ranking_constants.h historical profile values, message templates and rank thresholds; disabled until explicit deployment configuration |
| `Plugins/RankingSystem/Interfaces/IChannelManager.cs` | R85 source contract complete standalone; ranking_interfaces.h callback-based native channel service interface |
| `Plugins/RankingSystem/Interfaces/ICommandHandler.cs` | R85 source contract complete standalone; ranking_interfaces.h trusted message command callback contract |
| `Plugins/RankingSystem/Interfaces/ICommandModule.cs` | R85 source contract complete standalone; ranking_interfaces.h and ranking_commands.h native command registration contract |
| `Plugins/RankingSystem/Interfaces/ILocalizationManager.cs` | R85 source contract complete standalone; ranking_interfaces.h native localization data contract |
| `Plugins/RankingSystem/Interfaces/IServerGroupManager.cs` | R85 source contract complete standalone; ranking_interfaces.h async native group service contract |
| `Plugins/RankingSystem/Interfaces/IUserRepository.cs` | R85 source contract complete standalone; ranking_interfaces.h typed owner-side persistence contract |
| `Plugins/RankingSystem/Interfaces/IUserStatusUpdater.cs` | R85 source contract complete standalone; ranking_interfaces.h callback-based status update contract |
| `Plugins/RankingSystem/LocalizationManager.cs` | R85 source implementation complete standalone; ranking_localization.h legacy missing-translation marker variant over shared data-only loader |
| `Plugins/RankingSystem/Models/TSUser.cs` | R85 source implementation complete standalone; ranking_user.h all persistent model fields, managed tick representation and typed identifiers |
| `Plugins/RankingSystem/Modules/OnboardingCommandModule.cs` | R97 partial; ranking_credit_module.h concrete registered sendcredit/sendcredits/addcredit/addusercredit handlers with current actor, rights, unique recipient and atomic durable debit/credit; other onboarding commands, notification adapter and live plugin owner pending |
| `Plugins/RankingSystem/OnboardingModule.cs` | R91 partial; native/include/mssv/ranking_onboarding.h staged six-step onboarding, language/answer validation, UID binding, rule consent and channel/member proposals; private messages, localization integration, persistence and correlated side effects pending |
| `Plugins/RankingSystem/OnlineCounterModule.cs` | R86 partial; native/include/mssv/ranking_online_counter.h daily unique-user state, compatible JSON, reset-window and display; owner persistence, notification and scheduling pending |
| `Plugins/RankingSystem/Ranking.cs` | R91 partial; native/include/mssv/ranking_legacy_cycle.h serialized five-task periodic state machine and authorized rank edit preparation; concrete module composition, timer/event binding, import and reset commands pending |
| `Plugins/RankingSystem/RankingModule.cs` | R91 partial; native/include/mssv/ranking_legacy_cycle.h legacy rank user/export decoder with maximum-time deduplication and checked duration parsing, plus ranking_policy.h existing thresholds; old online update semantics, LiteDB data conversion and group execution pending |
| `Plugins/RankingSystem/Services/ChannelManager.cs` | R86 partial; native/include/mssv/ranking_policy.h bounded snapshot channel count and kick candidates; async create/delete/existence and owner authorization pending |
| `Plugins/RankingSystem/Services/CommandManager.cs` | R85 partial; ranking_commands.h normalized registry, staged module registration and trusted command dispatch; async module and live transport hookup pending |
| `Plugins/RankingSystem/Services/LocalizationManager.cs` | R85 source implementation complete standalone; ranking_localization.h JSON pack/directory load, country-language map and English/key fallback |
| `Plugins/RankingSystem/Services/MockUserRepository.cs` | R97 partial; ranking_user_repository.h native typed CRUD plus revision-checked atomic existing-user batch update; legacy LiteDB import and large DB parity pending |
| `Plugins/RankingSystem/Services/ServerGroupManager.cs` | R90 partial; native/include/mssv/ranking_group_requests.h epoch/UID/DB-ID checked group request preparation over existing native view and base commands; correlated hybrid group-list completion, authorized dispatch and async interface integration pending |
| `Plugins/RankingSystem/Services/UserStatusUpdater.cs` | R86 partial; native/include/mssv/ranking_policy.h staged online time/score, thresholds, levels, duration formatting, notices and rank-change planning; persistence, messages, onboarding and async orchestration pending |
| `Plugins/RankingSystem/StatisticsModule.cs` | R86 partial; native/include/mssv/ranking_online_counter.h initial poll skip and bounded compatible JSON sample append; durable storage, timestamp provider and scheduling pending |
| `Plugins/RankingSystem/TSUserRepository.cs` | R97 partial; ranking_user_repository.h native typed CRUD and revision-checked atomic existing-user batch update; legacy LiteDB import and migration pending |
| `Plugins/Watchparty/Watch.cs` | R87 partial; native/include/mssv/native_watch_party.h JSON POST body and bounded validated response URL; approved HTTPS POST worker and authorized command registration pending |
| `Plugins/whatIsPlaying/YouTube.cs` | R90 partial; native/include/mssv/native_legacy_media_plugins.h canonical YouTube ID, bounded metadata response, ISO duration and daily request counter; credentialed request scheduling and lifecycle pending |
| `Plugins/whatIsPlaying/nowPlaying.cs` | R90 partial; native/include/mssv/native_legacy_media_plugins.h literal local MP3 lookup, paged list, random selection and safe track announcement; confined catalog integration, playback command/event binding and channel commander pending |
| `TS3ABotUnitTests/ActualIcyDecoderTests.cs` | R93 partial test coverage; native/tests/native_icy_decoder_input_tests.cpp actual ICY decoder, clean EOF packet count and truncation checks; exact managed WAVE PCM and cross-backend comparison pending |
| `TS3ABotUnitTests/BackwardCompatibilityTests.cs` | R92 partial test coverage; native/tests/managed_resource_reference_tests.cpp old options omitted, provider callbacks and old/enhanced format selection; managed reflection/config schema and remaining compatibility cases pending |
| `TS3ABotUnitTests/BotCommandTests.cs` | R99 partial test coverage; native_expression_commands_tests.cpp real dispatcher, take/if/rng/eval, tail strings, optional argument, overload priority, alias, lazy side effects, rights, recursion and numeric limits; CLR enum/reflection, wrapped object, documentation and exact isolated-registry parity pending |
| `TS3ABotUnitTests/ColorGeneratorTests.cs` | R92 source test port/reconciled; native/tests/managed_utility_reference_tests.cpp seven style cases using intentional balanced native tags instead of legacy invalid nesting |
| `TS3ABotUnitTests/CryptoReferenceTests.cs` | R92 source test port/reconciled; native/tests/ts_crypto_tests.cpp existing session_reference_vectors verified against all four managed independent key/nonce/signature/wire fixtures; no new execution |
| `TS3ABotUnitTests/DecoderPipeFactoryTests.cs` | R94 partial test coverage; native/tests/opus_stream_tests.cpp existing voice_decoder_pool tests, codec switching and per-sender state; managed injected factory lifetime and consumer metadata/fault callbacks pending |
| `TS3ABotUnitTests/FfmpegArgumentsTests.cs` | R93 source test port/reconciled; native/tests/managed_ffmpeg_reference_tests.cpp exact URL argv, duplicated legacy seek placement and ICY stdin/stdout |
| `TS3ABotUnitTests/FfmpegHlsArgumentsTests.cs` | R93 source test port/reconciled; native/tests/managed_ffmpeg_reference_tests.cpp all HLS flags, literal URL/cookie, seek placement and quoted/invalid options; native optional rejection |
| `TS3ABotUnitTests/FfmpegHlsPlaybackTests.cs` | R93 partial test coverage; native/tests/native_hls_lifecycle_tests.cpp local HLS process/packet count, tail and completion; managed-vs-native exact PCM and pinned-runtime comparison pending |
| `TS3ABotUnitTests/FfmpegProcessFactoryTests.cs` | R93 partial test coverage; native/tests/managed_ffmpeg_reference_tests.cpp session-limit validation and ffmpeg_process_integration_tests.cpp redirected PCM/descriptor coverage; managed backend fallback/reflection cases require native deployment-policy replacement |
| `TS3ABotUnitTests/FfmpegProducerStreamTests.cs` | R93 partial test coverage; native/tests/managed_ffmpeg_reference_tests.cpp HLS EOF/reconnect policy; native_icy_decoder_input_tests.cpp fragmented metadata/truncation, ffmpeg_audio_pipeline_tests.cpp EOF/tail/backpressure; exact managed offsets, callback faults and HTTP cancellation races pending |
| `TS3ABotUnitTests/FfmpegProducerTests.cs` | R93 partial test coverage; native/tests/process_supervision_tests.cpp and process_supervision_conformance_tests.cpp native errno classes; managed exception/message formatting not retained |
| `TS3ABotUnitTests/FfmpegResourceComparisonTests.cs` | R93 partial test coverage; native/tests/ffmpeg_resource_baseline.cpp synthetic native fan-out, proc CPU/RSS/thread metrics; managed comparative workload and identical output-byte benchmark pending |
| `TS3ABotUnitTests/FfmpegStartAdmissionGateTests.cs` | R93 source test port/reconciled; native/tests/process_supervision_tests.cpp existing fresh starts, 250 ms cooldown, one probe, bounded exponential backoff, success and non-resource failure cases |
| `TS3ABotUnitTests/HistoryTests.cs` | R97 source test port/reconciled; native/tests/native_durable_history_credit_tests.cpp durable reopen, play count, ordering, rename, delete, first invoker and allocator tests replacing commented legacy test body; execution and legacy database import qualification pending |
| `TS3ABotUnitTests/IdentityReferenceTests.cs` | R92 source test port/reconciled; native/tests/ts_identity_tests.cpp existing scalar-one private/public/combined/official forms, UID, offset and all seven security scores; no new execution |
| `TS3ABotUnitTests/ImageUtilTests.cs` | R96 partial test coverage; native/tests/managed_image_reference_tests.cpp PNG resize, all seven raster formats, animated GIF timings, nonraster and size limits; opt-in MagickWand and trusted raster policy qualification pending |
| `TS3ABotUnitTests/LicenseReferenceTests.cs` | R93 partial test coverage; native/tests/ts_license_tests.cpp matching three-block structure, hashes, truncation and version fixture; independent Edwards derivation and challenge arithmetic require full reconciliation |
| `TS3ABotUnitTests/M3uParserTests.cs` | R92 source test port/reconciled; native/tests/managed_resource_reference_tests.cpp all three original fixtures including Windows paths, byte fragmentation and withheld results |
| `TS3ABotUnitTests/NativeFfmpegProcessTests.cs` | R93 partial test coverage; native/tests/process_supervisor_failure_injection_tests.cpp cleanup failure/stop escalation; ffmpeg_process_integration_tests.cpp cancellation cleanup; adapter-specific admission fence concurrency, duration and blocked read pending |
| `TS3ABotUnitTests/NativeFfmpegSessionTests.cs` | R93 partial test coverage; native/tests/managed_ffmpeg_reference_tests.cpp all argv admission fixtures; ffmpeg_process_integration_tests.cpp real pipe transfer; specific duration/one-take/missing-executable ABI qualification pending |
| `TS3ABotUnitTests/NativeOpusBoundaryBenchmark.cs` | R96 partial test coverage; native/tests/native_opus_boundary_benchmark.cpp native graph/ABI 32 warmup/256 measured frames, all six fragmentation cases and balanced ABBA/BAAB digest+CPU samples; managed GC allocation and pinned cross-language reference remain pending |
| `TS3ABotUnitTests/NativeOpusParityTests.cs` | R93 partial test coverage; native/tests/opus_stream_tests.cpp existing direct-libopus encoder/decoder reference, bitrate and pool cases; native_audio_pipeline_tests.cpp fragmented inputs/backpressure; managed wrapper and mapped-library identity checks pending |
| `TS3ABotUnitTests/NativePcmParityTests.cs` | R92 partial test coverage; native/tests/pcm_processing_tests.cpp prior all-signed-sample gain vectors and new managed stereo sizes/canaries; pinned managed-vs-native ABI differential execution remains pending |
| `TS3ABotUnitTests/NativeQuickLzParityTests.cs` | R94 partial test coverage; native/tests/ts_quicklz_tests.cpp expanded to all 68 managed length/mode inputs with bounded native roundtrips and prior independent known-answer vectors; cross-language byte differential and pinned ABI execution pending |
| `TS3ABotUnitTests/NativeRightsTreeReferenceTests.cs` | R100 source test port/reconciled; native_rights_policy_reference_tests.cpp both original TOML fixtures through existing parser/compiler and real OR matcher, nested deny/sibling union, nonmatching ancestor and added fail-closed command checks; execution pending |
| `TS3ABotUnitTests/NativeSessionLibraryTests.cs` | R94 source test port/reconciled; native/tests/managed_storage_reference_tests.cpp managed verified-file data fixtures, path/digest/mode/symlink/size/FIFO rejection and open inode bytes after replacement; native optional status, no dlopen |
| `TS3ABotUnitTests/NativeTokenSnapshotExporterTests.cs` | R94 partial test coverage; native/tests/managed_storage_reference_tests.cpp exact Unicode/date sentinel and sorted rows, missing collection, malformed UID, duplicate and overflow rejection; actual read-only LiteDB extraction and UTC normalization pending |
| `TS3ABotUnitTests/NativeVoiceMixTests.cs` | R93 partial test coverage; native/tests/ts_voice_mix_abi_tests.cpp existing epoch, stereo decode, capacity/departure/expiry, partial/overflow tests; pinned managed wrapper differential remains pending |
| `TS3ABotUnitTests/NativeVoiceReceiveOwnerTests.cs` | R95 partial test coverage; native/tests/ts_voice_mix_abi_tests.cpp new directly linked owner/binding fixture with unauthorized/unknown/endpoint rejection, stale epoch, departure, pressure and expiry; pinned managed wrapper disposal comparison remains reference-only |
| `TS3ABotUnitTests/ProcessSupervisionConformanceTests.cs` | R92 source test port/reconciled; native/tests/process_supervision_conformance_tests.cpp existing shared TSV classification and gate policy fixture, cooldown/probe/success/non-resource paths; no new execution |
| `TS3ABotUnitTests/ProductionCompatibilityTests.cs` | R95 partial test coverage; native/tests/managed_service_reference_tests.cpp actual native document read-only probe, missing and malformed no-write cases; actual legacy LiteDB read remains pending |
| `TS3ABotUnitTests/ResourceFactoriesTests.cs` | R92 source test port/reconciled; native/tests/managed_resource_reference_tests.cpp all YouTube match/restore assertions over existing native provider |
| `TS3ABotUnitTests/RingQueueTest.cs` | R92 source test port/reconciled; native/tests/managed_utility_reference_tests.cpp duplicate/over-capacity rejection, gaps, modular wrap and block growth; native bool rejection replaces managed exceptions |
| `TS3ABotUnitTests/Runtime10DependencyTests.cs` | R95 partial test coverage; native/tests/managed_service_reference_tests.cpp native durable document commit/failure and linked core-plugin registry publication/revocation; SQLite transaction and managed source compiler not equivalent, retained for audit |
| `TS3ABotUnitTests/RuntimeTargetTests.cs` | R95 source test port/reconciled; native/tests/managed_service_reference_tests.cpp C++20 compile-time language contract and native runtime identity replaces CLR reflection assertion; binary dependency qualification pending |
| `TS3ABotUnitTests/ShuffleTests.cs` | R92 source test port/reconciled; native/tests/managed_utility_reference_tests.cpp all lengths 1..999, both directions, normal/listed/LFSR permutation checks |
| `TS3ABotUnitTests/SpanSplitterLifetimeTests.cs` | R92 source test port/reconciled; native/tests/managed_utility_reference_tests.cpp borrowed slices, consecutive/trailing empty fields, lifetime and missing delimiter |
| `TS3ABotUnitTests/TS3MessageParserTests.cs` | R95 partial test coverage; native/tests/managed_message_reference_tests.cpp original typed channel/composing/client-list and raw shared row cases; long permission-list, historical initserver and malformed compatibility fixtures pending |
| `TS3ABotUnitTests/TextSplitterTests.cs` | R92 source test port/reconciled; native/tests/managed_utility_reference_tests.cpp original multilingual fixture, all budgets 4..8191, escaped token budget and exact join |
| `TS3ABotUnitTests/TokenManagerDurabilityTests.cs` | R93 partial test coverage; native/tests/native_token_store_tests.cpp existing durable rotation/reopen, expiry, failure leaves old value, exclusive owner and revoke; exact managed LiteDB/timezone/concurrent rotation tests pending |
| `TS3ABotUnitTests/UtilsTests.cs` | R92 partial test coverage; native/tests/managed_utility_reference_tests.cpp all 100000 seed roundtrips; cryptographic version catalog self-check pending |
| `TS3ABotUnitTests/VoiceReceiveAdmissionTests.cs` | R94 source test port/reconciled; native/tests/managed_voice_admission_reference_tests.cpp all five original endpoint/epoch, replay lanes/wrap, capacity, shared rate credit and explicit cleartext cases |
| `TS3ABotUnitTests/VoiceTransportBoundaryTests.cs` | R98 partial test coverage; ts_session_receive_tests.cpp real synthetic session EAX voice+whisper, verified outer sequence versus inner ID, tamper, replay after policy change, plaintext wipe and cleartext rejection; complete managed differential and actual UDP owner fixture pending |
| `TS3ABotUnitTests/VoiceUdpLoopbackTests.cs` | R93 partial test coverage; native/tests/ts_udp_socket_tests.cpp existing real local selected-peer/wrong-endpoint filtering; ts_session_receive_tests.cpp authenticated receive window; combined encrypted voice socket fixture pending |
| `TS3ABotUnitTests/WebListenerTests.cs` | R95 partial test coverage; native/tests/managed_service_reference_tests.cpp binding plans and 3000000 body limit constant; native local socket test exists; real public TCP/Kestrel replacement and port-zero fixture pending |
| `TS3ABotUnitTests/WebRequestLimitTests.cs` | R95 partial test coverage; native/tests/managed_service_reference_tests.cpp native header-only parser rejects oversized and small POST before body; real body-enabled endpoint and HTTP 413 parity pending |
| `TS3ABotUnitTests/YoutubeIntegrationTests.cs` | R95 partial test coverage; native/tests/managed_youtube_reference_tests.cpp deterministic HLS, null bitrate, codec/resolution/audio-only/direct preference and unusable input fixtures; external yt-dlp and error transformation cases pending |
| `TS3AudioBot/Algorithm/IFilterAlgorithm.cs` | C++ exact/ASCII IC3/prefix filter added (source-only; Hamming unsupported as in reference) |
| `TS3AudioBot/Algorithm/LruCache.cs` | C++ bounded LRU added (source-only; stale-list removal fixed) |
| `TS3AudioBot/Algorithm/TimedCache.cs` | C++ bounded monotonic timed cache added (source-only; capacity policy and synchronized cleanup) |
| `TS3AudioBot/Audio/AudioValues.cs` | R63 source implementation complete; native_audio_values.h and pipeline human-volume adapter; execution/parity pending |
| `TS3AudioBot/Audio/CustomTargetPipe.cs` | R64 partial native_voice_targets.h owned channel/client/group subscriptions and immutable destination snapshot; dynamic reattachment and live transport owner pending |
| `TS3AudioBot/Audio/FfmpegArguments.cs` | R72 source implementation complete; native_ffmpeg_arguments.h literal URL/ICY/HLS argv, legacy seek placement and administrator option parser |
| `TS3AudioBot/Audio/FfmpegProcess.cs` | R105 partial; the daemon starts its existing NativePlaybackSession on the shared connection worker pool and uses the same process-session quota with stderr discarded; full factory/environment migration pending |
| `TS3AudioBot/Audio/FfmpegProducer.cs` | R107 partial; trusted startup and authenticated local commands use the same cancellable decoder worker and verified transport; seek/retry and HTTP/HLS/ICY orchestration pending |
| `TS3AudioBot/Audio/FfmpegStartAdmissionGate.cs` | R69 source implementation complete; existing spawn_admission_gate.h/.cpp and process_supervisor.h; reconciled equivalent native implementation using steady clock, no duplicate code |
| `TS3AudioBot/Audio/IPlayerSource.cs` | R69 source implementation complete; native_playback_source.h typed source interface and callbacks; asynchronous seek orchestration belongs to owner |
| `TS3AudioBot/Audio/IVoiceTarget.cs` | R64 partial native_voice_targets.h typed target interface/state; existing sink attachment owner pending |
| `TS3AudioBot/Audio/NativeFfmpegProcess.cs` | R72 source implementation complete; native_ffmpeg_process.h one-start RAII adapter, serialized cleanup fence and owner-polled duration; no dedicated observation thread |
| `TS3AudioBot/Audio/NativeFfmpegSession.cs` | R72 source implementation complete; native_ffmpeg_process.h direct linked session ABI, checked argv, descriptor transfer, quota/preflight, stop and duration |
| `TS3AudioBot/Audio/NativeOpusDecoder.cs` | R68 source implementation complete; native_audio_codec_pipes.h existing decoder pool and direct ABI; managed pin and loader replaced by linked native target; graph owner wiring pending |
| `TS3AudioBot/Audio/NativeOpusEncoder.cs` | R68 partial; native_audio_codec_pipes.h direct linked stream and existing opus_stream ABI; native config and diagnostic integration pending |
| `TS3AudioBot/Audio/NativePcmGain.cs` | R68 partial; existing native_audio_pipes.h VolumePipe direct PCM ABI; native config/diagnostics and compatibility policy pending |
| `TS3AudioBot/Audio/NativePcmMix.cs` | R68 source implementation complete; native_audio_codec_pipes.h direct existing PCM arithmetic ABI in owned merge; graph owner wiring pending |
| `TS3AudioBot/Audio/NativeSessionLibrary.cs` | R77 source implementation complete; native_pinned_session_library.h bounded file SHA-256 verification, ownership checks, held-FD dlopen and required exports; optional validation adapter, direct linked service unchanged |
| `TS3AudioBot/Audio/NativeVoiceMix.cs` | R70 source implementation complete; native_voice_receive_owner.h linked mix ABI ownership and checked read/count/lifecycle; no managed loader |
| `TS3AudioBot/Audio/NativeVoiceReceiveOwner.cs` | R98 partial; native_voice_receive_owner.h plus native_voice_transport_observer.h direct authenticated outer sequence/full-payload bridge over OwnedConnection/OwnedReconnect normal shared poll path; explicit trusted sender visibility/consent, activation and live qualification pending |
| `TS3AudioBot/Audio/PlayInfo.cs` | Native resource/playlist model or API mapping added (source-only; storage/serialization/owner integration pending) |
| `TS3AudioBot/Audio/PlayInfoEventArgs.cs` | R65 source implementation complete; native_call_models.h playback event data model; event emission owner pending |
| `TS3AudioBot/Audio/PlayManager.cs` | R116 partial; the opt-in daemon uses native playlist tickets for local files, named-list append/replacement and authenticated adjacent-track navigation with retained per-index grants; general resolver registration, further player controls and general command replies pending |
| `TS3AudioBot/Audio/PlaybackSourceSlot.cs` | R69 source implementation complete; native_playback_source.h atomic immutable shared snapshots and conditional publication/retirement |
| `TS3AudioBot/Audio/Player.cs` | R115 partial; the opt-in daemon advances local command tracks at EOF and now toggles pause/resume on the generation-bound shared reactor without replacing the decoder or socket; general hooks, seek and scratch custody pending |
| `TS3AudioBot/Audio/SongEndEventArgs.cs` | R65 source implementation complete; native_call_models.h native end event; event emission owner pending |
| `TS3AudioBot/Audio/SongInfoChanged.cs` | R65 source implementation complete; native_call_models.h title and generation event model; event emission owner pending |
| `TS3AudioBot/Audio/StallCheckPipe.cs` | R64 source implementation complete; native_audio_pipes.h legacy call-count cooldown; caller wiring pending |
| `TS3AudioBot/Audio/StreamAudioPlayerSource.cs` | R69 source implementation complete; native_playback_source.h owned stream adapter, EOF once and unsupported seek |
| `TS3AudioBot/Audio/VoiceReceiveAdmission.cs` | R70 source implementation complete; native_voice_receive_owner.h endpoint snapshot, epoch, replay and rate admission |
| `TS3AudioBot/Bot.cs` | R104 partial; native_media_service.h owns bounded unique bot lifetime routes, actual resolver completion dispatch, fairness and retirement; native_service_poll.h includes resolver wake in existing poll; live daemon composition and response transport pending |
| `TS3AudioBot/BotManager.cs` | R79 partial; native_bot_manager_view.h autorun profile selection plus existing NativeBotLifecycle/NativeBotRegistry create, lookup, erase, shutdown; profile launch and interactive setup wiring pending |
| `TS3AudioBot/CallerInfo.cs` | R100 partial; native_call_models.h dispatcher budget and native_rights_command_gate.h explicit authenticated TS invocation, current context and no implicit bypass; live event ownership pending |
| `TS3AudioBot/ClientCall.cs` | R65 source implementation complete; native_call_models.h typed client call and trusted rights context adapter; event owner wiring pending |
| `TS3AudioBot/CommandSystem/Ast/AstCommand.cs` | C++ parser/AST counterpart added (source-only; partial AST contract) |
| `TS3AudioBot/CommandSystem/Ast/AstError.cs` | R71 partial; native_ast_error.h bounded UTF16 error model and legacy marker formatting; parser error emission pending |
| `TS3AudioBot/CommandSystem/Ast/AstNode.cs` | C++ parser/AST counterpart added (source-only; partial AST contract) |
| `TS3AudioBot/CommandSystem/Ast/AstType.cs` | C++ parser/AST counterpart added (source-only; partial AST contract) |
| `TS3AudioBot/CommandSystem/Ast/AstValue.cs` | C++ parser/AST counterpart added (source-only; partial AST contract) |
| `TS3AudioBot/CommandSystem/Ast/StringType.cs` | C++ parser/AST counterpart added (source-only; partial AST contract) |
| `TS3AudioBot/CommandSystem/BotCommand.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/CommandAttribute.cs` | R66 source implementation complete; native_command_binding.h explicit command/usage metadata; no reflection |
| `TS3AudioBot/CommandSystem/CommandException.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/CommandManager.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/CommandParser.cs` | C++ parser/AST counterpart added (source-only; partial AST contract) |
| `TS3AudioBot/CommandSystem/CommandResults/IAudioResourceResult.cs` | Native queue/resource data and codec counterpart (source-only; owner and durable storage pending) |
| `TS3AudioBot/CommandSystem/CommandResults/IWrappedResult.cs` | R66 partial; native_command_binding.h explicit JSON result projection; general typed wrapped values pending |
| `TS3AudioBot/CommandSystem/CommandResults/PickObjectCommand.cs` | R66 partial; native_command_binding.h cached public JSON member selection; dispatcher value integration pending |
| `TS3AudioBot/CommandSystem/CommandResults/TailString.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/CommandSystemExtensions.cs` | R74 partial; native_command_extensions.h injector filter default/lazy and native command result text projection; asynchronous/culture-dependent command object formatting pending |
| `TS3AudioBot/CommandSystem/CommandSystemTypes.cs` | R66 partial; native_command_binding.h explicit normal parameter priority; advanced types and full typed binder pending |
| `TS3AudioBot/CommandSystem/Commands/AliasCommand.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/Commands/AppliedCommand.cs` | R66 source implementation complete; native_command_binding.h per-call lazy bound and forwarded arguments |
| `TS3AudioBot/CommandSystem/Commands/CommandGroup.cs` | C++ group selection added (source-only; handler dispatch remains) |
| `TS3AudioBot/CommandSystem/Commands/FunctionCommand.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/Commands/ICommand.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/Commands/LazyCommand.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/Commands/OverloadedFunctionCommand.cs` | R99 partial; native_command_binding.h explicit typed integer probes (signed/unsigned checked range), overload ordering, cached lazy arguments and context/error precedence; full conversion matrix and general typed/wrapped results pending |
| `TS3AudioBot/CommandSystem/Commands/ResultCommand.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/Commands/RootCommand.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/ExecutionInformation.cs` | Native dispatcher/typed result/lazy argument counterpart (source-only; full binder/handler parity pending) |
| `TS3AudioBot/CommandSystem/ICommandBag.cs` | R66 source implementation complete; native_command_binding.h explicit registrations and rights collection; staged owner wiring pending |
| `TS3AudioBot/CommandSystem/StaticList.cs` | Native bounded span/IO helpers (source-only; caller migration pending) |
| `TS3AudioBot/CommandSystem/Text/AppliedTextMod.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CommandSystem/Text/Color.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CommandSystem/Text/LongTextBehaviour.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CommandSystem/Text/LongTextTransform.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CommandSystem/Text/TextMod.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CommandSystem/Text/TextModBuilder.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CommandSystem/Text/TextModFlag.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CommandSystem/Text/TextModHelper.cs` | Native styled text and bounded UTF-8 splitting counterpart (source-only; exact formatting parity pending) |
| `TS3AudioBot/CompatibilityProbe.cs` | R78 partial; native_compatibility_probe.h read-only offline native document validation via native_db_store.h decoder; legacy LiteDB read compatibility remains pending |
| `TS3AudioBot/Config/Config.cs` | R76 partial; native_config_repository.h native root/profile read/create/save/copy/delete, TOML writer and layered schema cache; live config wiring, unknown key and comment preservation, full legacy TOML pending |
| `TS3AudioBot/Config/ConfigArray.cs` | Native configuration tree/path/schema/state counterpart (source-only; parser, dynamic creation and change events pending) |
| `TS3AudioBot/Config/ConfigDynamicTable.cs` | Native configuration tree/path/schema/state counterpart (source-only; parser, dynamic creation and change events pending) |
| `TS3AudioBot/Config/ConfigEnumerable.cs` | Native configuration tree/path/schema/state counterpart (source-only; parser, dynamic creation and change events pending) |
| `TS3AudioBot/Config/ConfigHelper.cs` | Native bounded TOML subset and JSON configuration tree adapter (source-only; full TOML and legacy conversion parity pending) |
| `TS3AudioBot/Config/ConfigPart.cs` | Native configuration tree/path/schema/state counterpart (source-only; parser, dynamic creation and change events pending) |
| `TS3AudioBot/Config/ConfigStructs.cs` | Native root/bot schema and defaults (source-only; cross-field validators, full uint64, password hashing and time parsing pending) |
| `TS3AudioBot/Config/ConfigTable.cs` | Native configuration tree/path/schema/state counterpart (source-only; parser, dynamic creation and change events pending) |
| `TS3AudioBot/Config/ConfigUpgrade2.cs` | R76 source implementation complete; native_config_repository.h explicit offline bot layout migration with case-insensitive pattern, no-overwrite rename and per-file outcomes; safe profile names and trusted directory required |
| `TS3AudioBot/Config/ConfigValue.cs` | Native configuration tree/path/schema/state counterpart (source-only; parser, dynamic creation and change events pending) |
| `TS3AudioBot/Core.cs` | R79 partial; native_core_lifecycle.h explicit ordered startup/shutdown, pending operations, reverse cleanup custody and interrupt escalation; real module composition pending |
| `TS3AudioBot/DbStore.cs` | R97 partial; native_db_store.h revision-scoped bounded atomic multi-row commit with definitive/uncertain result handling; LiteDB conversion, indexed history/statistics and live wiring pending |
| `TS3AudioBot/Dependency/BasicInjector.cs` | Native typed service graph/injector counterpart (source-only; explicit factory registration and core wiring pending) |
| `TS3AudioBot/Dependency/ChainedInjector.cs` | Native typed service graph/injector counterpart (source-only; explicit factory registration and core wiring pending) |
| `TS3AudioBot/Dependency/DependencyBuilder.cs` | Native typed service graph/injector counterpart (source-only; explicit factory registration and core wiring pending) |
| `TS3AudioBot/Dependency/IInjector.cs` | Native typed service graph/injector counterpart (source-only; explicit factory registration and core wiring pending) |
| `TS3AudioBot/Dependency/InjectorExtensions.cs` | Native typed service graph/injector counterpart (source-only; explicit factory registration and core wiring pending) |
| `TS3AudioBot/Dependency/Module.cs` | Native typed service graph/injector counterpart (source-only; explicit factory registration and core wiring pending) |
| `TS3AudioBot/Dependency/NullInjector.cs` | Native typed service graph/injector counterpart (source-only; explicit factory registration and core wiring pending) |
| `TS3AudioBot/Environment/Stats.cs` | R73 partial; native_usage_stats.h bounded counters, per-factory playback time and ring-indexed interval sampling; persistence, aggregation and explicit upload policy pending |
| `TS3AudioBot/Environment/SystemData.cs` | R73 partial; native_system_data.h native compiler/platform identification, bounded os-release reads and build metadata model; generated build identity wiring pending |
| `TS3AudioBot/Environment/SystemMonitor.cs` | R73 source implementation complete; native_system_data.h native process CPU/RSS and bounded 60-sample history; reactor sampling and report API wiring pending |
| `TS3AudioBot/Error.cs` | R69 source implementation complete; native_bot_values.h native exception message precedence and nested exception pointers |
| `TS3AudioBot/Helper/AttributeStrings.cs` | R69 source implementation complete; native_bot_values.h warning text |
| `TS3AudioBot/Helper/Const.cs` | R69 source implementation complete; native_bot_values.h path/config/session constants |
| `TS3AudioBot/Helper/Diagnose/SelfDiagnoseLevel.cs` | R63 source implementation complete; native_diagnostics.h; execution/parity pending |
| `TS3AudioBot/Helper/Diagnose/SelfDiagnoseMessage.cs` | R63 source implementation complete; native_diagnostics.h JSON fields; core diagnostics owner and parity pending |
| `TS3AudioBot/Helper/IJsonConfig.cs` | R71 source implementation complete; native_json_config.h explicit JSON config interface, string mode, bounded parse and serialization; compact instead of indented |
| `TS3AudioBot/Helper/ImageUtil.cs` | R80 partial; native_image_util.h MagickWand raster image decode, bounded dimensions/frames, resize, JPEG/GIF encoding; trusted policy initialization, dependency, stream and owner wiring pending |
| `TS3AudioBot/Helper/Interactive.cs` | R73 partial; native_interactive.h bounded synchronous CLI prompts and EOF cancellation; async setup orchestration pending |
| `TS3AudioBot/Helper/LimitStream.cs` | Native bounded span/IO helpers (source-only; caller migration pending) |
| `TS3AudioBot/Helper/TextUtil.cs` | R75 partial; native_text_util.h answer, BB URL and quotes, unbiased random token and bounded simple/digital/XML duration parsing; .NET Unicode and extreme duration parity pending |
| `TS3AudioBot/Helper/TomlTools.cs` | Native configuration tree/path/schema/state counterpart (source-only; parser, dynamic creation and change events pending) |
| `TS3AudioBot/Helper/Util.cs` | R75 partial; native_util.h byte formatting, reversible seed mapping, filename check, successful-result selection and dictionary/value helpers; JSONPath, embedded resources and task/log integration pending |
| `TS3AudioBot/Helper/WebWrapper.cs` | R80 partial; native_web_wrapper.h bounded libcurl worker transport with deadline, cancellation, approved address pin, redirect re-admission, TLS verification and JSON result; streaming, full managed parity, dependency and owner wiring pending |
| `TS3AudioBot/History/AudioLogEntry.cs` | R102 source audit advanced; native_history.h durable record and native_library_commands.h managed Id/UserInvokeId/UserUid/PlayCount/Timestamp/AudioResource wire fields with checked UTC ISO timestamp; actual legacy import qualification pending |
| `TS3AudioBot/History/HistoryManager.cs` | R101 source audit advanced; native_history_store.h durable history plus actual query/rename/delete/play/enqueue commands; live successful-play logging, legacy import, chat confirmation and broken-link scan pending |
| `TS3AudioBot/History/HistorySaveData.cs` | Native history state/model/query counterpart added (source-only; durable storage/migration pending) |
| `TS3AudioBot/History/IHistoryFormatter.cs` | Native token-budget history formatting (source-only; localization/owner wiring pending) |
| `TS3AudioBot/History/SearchQuery.cs` | Native history state/model/query counterpart added (source-only; durable storage/migration pending) |
| `TS3AudioBot/History/SmartHistoryFormatter.cs` | Native token-budget history formatting (source-only; localization/owner wiring pending) |
| `TS3AudioBot/InvokerData.cs` | R65 source implementation complete; native_call_models.h UID and anonymous data model; caller wiring pending |
| `TS3AudioBot/Limits.cs` | R69 source implementation complete; native_bot_values.h exact legacy image limits; backend-specific tighter bounds unchanged |
| `TS3AudioBot/Localization/DynamicResourceManager.cs` | R74 source implementation complete; native_localization.h bounded dynamic resource sets, lookup and invariant fallback; explicit culture rather than thread-local CLR resources |
| `TS3AudioBot/Localization/LocalStr.cs` | R69 source implementation complete; native_bot_values.h owning localized string value; translation manager separate |
| `TS3AudioBot/Localization/LocalizationManager.cs` | R74 partial; native_localization.h per-bot language selection, parent fallback and data-only JSON pack loading; external pack conversion/download and live wiring pending |
| `TS3AudioBot/Localization/strings.Designer.cs` | R74 source implementation complete; native_localization.h all 291 generated string accessors and embedded default entries from strings.resx; command call-site wiring pending |
| `TS3AudioBot/MainCommands.cs` | R104 partial; media commands now preserve invocation origin for reauthorization and completion routing, no-argument play uses admitted resume callback or current queue; actual reply delivery and typed resource overloads pending |
| `TS3AudioBot/Playlists/LoopMode.cs` | Native resource/playlist model or API mapping added (source-only; storage/serialization/owner integration pending) |
| `TS3AudioBot/Playlists/Parser/JspfContent.cs` | R73 source implementation complete; native_jspf.h bounded native JSON playlist parser/writer, locations, metadata and duration; resolver wiring pending |
| `TS3AudioBot/Playlists/Playlist.cs` | R101 source audit advanced; native_resource_playlist.h adds bounded move and rename, original range semantics retained; durable merge rejects truncation explicitly |
| `TS3AudioBot/Playlists/PlaylistApiExtensions.cs` | Native resource/playlist model or API mapping added (source-only; storage/serialization/owner integration pending) |
| `TS3AudioBot/Playlists/PlaylistIO.cs` | R103 source audit advanced; playlist store revision guards async list edits and import create/merge in one atomic publication; legacy glob/cache and full compatibility pending |
| `TS3AudioBot/Playlists/PlaylistItem.cs` | Native resource/playlist model or API mapping added (source-only; storage/serialization/owner integration pending) |
| `TS3AudioBot/Playlists/PlaylistManager.cs` | R114 source audit advanced; the opt-in daemon reads, creates, appends local files, changes list and item titles, reorders/removes items, clears, merges and confirms deletion of named playlists on the serialized native store worker; remaining management and .mix edits pending |
| `TS3AudioBot/Playlists/Shuffle/IShuffleAlgorithm.cs` | Existing native shuffle/cursor reconciled with new queue manager (partial; not newly rewritten) |
| `TS3AudioBot/Playlists/Shuffle/LinearFeedbackShiftRegister.cs` | Existing native shuffle/cursor reconciled with new queue manager (partial; not newly rewritten) |
| `TS3AudioBot/Playlists/Shuffle/ListedShuffle.cs` | R63 source implementation complete; playlist_listed_shuffle.h, seeded stable permutation, bounded legacy playlist length; execution/parity pending |
| `TS3AudioBot/Playlists/Shuffle/NormalOrder.cs` | Existing native shuffle/cursor reconciled with new queue manager (partial; not newly rewritten) |
| `TS3AudioBot/Plugins/ITabPlugin.cs` | R67 partial; native_plugins.h explicit native interfaces and metadata; native resolver and external plugin ABI pending |
| `TS3AudioBot/Plugins/Plugin.cs` | R67 partial; native_plugins.h lifecycle, linked factory, per-bot and core instances; file discovery, resolver plugins and actual transactional publication pending |
| `TS3AudioBot/Plugins/PluginCommandBag.cs` | R67 source implementation complete; native_command_binding.h and native_plugins.h explicit command bags in plugin instances; reflection replaced |
| `TS3AudioBot/Plugins/PluginExtensions.cs` | R67 partial; native_plugins.h explicit logger category; logging backend pending |
| `TS3AudioBot/Plugins/PluginManager.cs` | R67 partial; native_plugins.h lookup, start/stop/disable, bot cleanup and overview; discovery and service-owner integration pending |
| `TS3AudioBot/Plugins/PluginObjects.cs` | R67 partial; native_plugins.h owned instance and command bag; actual dispatcher publication owner pending |
| `TS3AudioBot/Plugins/PluginResponse.cs` | R67 source implementation complete; native_plugins.h exact enum order |
| `TS3AudioBot/Plugins/PluginStatus.cs` | R67 source implementation complete; native_plugins.h exact enum order |
| `TS3AudioBot/Properties.cs` | R79 reconciled managed-only assembly metadata; duplicate InternalsVisibleTo(TS3ABotUnitTests) has no native runtime behavior; native compile-time access unchanged; see native/NATIVE_ACCESS_POLICY.md |
| `TS3AudioBot/Properties/InternalsVisibleTo.cs` | R79 reconciled managed-only assembly metadata; identical InternalsVisibleTo(TS3ABotUnitTests), no native runtime behavior; see native/NATIVE_ACCESS_POLICY.md |
| `TS3AudioBot/ResourceFactories/AudioResource.cs` | Native resource/playlist model or API mapping added (source-only; storage/serialization/owner integration pending) |
| `TS3AudioBot/ResourceFactories/AudioTags/AudioTagReader.cs` | R63 partial native_audio_tags.h and native_media_provider.h adapter; descriptor I/O, unsupported ID3 flags and parity pending |
| `TS3AudioBot/ResourceFactories/AudioTags/BinaryReaderBigEndianExtensions.cs` | R63 source implementation complete for bounded byte spans; native_audio_tags.h; strict syncsafe and short-read handling; execution/parity pending |
| `TS3AudioBot/ResourceFactories/AudioTags/M3uReader.cs` | Native incremental M3U/HLS metadata reader added (source-only; URI validator integration pending) |
| `TS3AudioBot/ResourceFactories/BandcampResolver.cs` | Native provider orchestration and typed backend contract (source-only; HTTP/extraction and integration pending) |
| `TS3AudioBot/ResourceFactories/IPlaylistResolver.cs` | Native resolver registry/capabilities/selection counterpart (source-only; providers and worker integration pending) |
| `TS3AudioBot/ResourceFactories/IResolver.cs` | Native resolver registry/capabilities/selection counterpart (source-only; providers and worker integration pending) |
| `TS3AudioBot/ResourceFactories/IResourceResolver.cs` | Native resolver registry/capabilities/selection counterpart (source-only; providers and worker integration pending) |
| `TS3AudioBot/ResourceFactories/ISearchResolver.cs` | Native resolver registry/capabilities/selection counterpart (source-only; providers and worker integration pending) |
| `TS3AudioBot/ResourceFactories/IThumbnailResolver.cs` | Native resolver registry/capabilities/selection counterpart (source-only; providers and worker integration pending) |
| `TS3AudioBot/ResourceFactories/MatchCertainty.cs` | Native resolver registry/capabilities/selection counterpart (source-only; providers and worker integration pending) |
| `TS3AudioBot/ResourceFactories/MediaResolver.cs` | Native media provider orchestration and ICY/image/playlist flow (source-only; descriptor, HTTP, tag and playlist decoder backends pending) |
| `TS3AudioBot/ResourceFactories/PlayResource.cs` | Native resource/playlist model or API mapping added (source-only; storage/serialization/owner integration pending) |
| `TS3AudioBot/ResourceFactories/ResolveContext.cs` | R104 source audit advanced; service routing/cancellation and common poll readiness, original principal and origin in completion reports; actual provider backend and transport reply admission pending |
| `TS3AudioBot/ResourceFactories/ResourceResolver.cs` | R103 source audit advanced; native_resolver_jobs.h uses existing fixed shared pool and eventfd, typed link/playlist/by-id resolution, cancellation, route identity and temporary-result retirement; provider backend wiring and differential execution pending |
| `TS3AudioBot/ResourceFactories/SongInfo.cs` | Native resource/playlist model or API mapping added (source-only; storage/serialization/owner integration pending) |
| `TS3AudioBot/ResourceFactories/SoundcloudResolver.cs` | Native provider orchestration and typed backend contract (source-only; HTTP/extraction and integration pending) |
| `TS3AudioBot/ResourceFactories/TwitchResolver.cs` | Native provider orchestration and typed backend contract (source-only; HTTP/extraction and integration pending) |
| `TS3AudioBot/ResourceFactories/Youtube/Json.cs` | R74 source implementation complete; native_youtube_json.h all legacy YouTube DTOs and bounded typed decoding; provider/API wiring pending |
| `TS3AudioBot/ResourceFactories/Youtube/LoaderPriority.cs` | Native format models/selection and literal yt-dlp argv counterpart (source-only; process/JSON integration pending) |
| `TS3AudioBot/ResourceFactories/Youtube/PlaybackMode.cs` | Native format models/selection and literal yt-dlp argv counterpart (source-only; process/JSON integration pending) |
| `TS3AudioBot/ResourceFactories/Youtube/VideoCodec.cs` | Native format models/selection and literal yt-dlp argv counterpart (source-only; process/JSON integration pending) |
| `TS3AudioBot/ResourceFactories/Youtube/VideoData.cs` | Native format models/selection and literal yt-dlp argv counterpart (source-only; process/JSON integration pending) |
| `TS3AudioBot/ResourceFactories/Youtube/YoutubeResolver.cs` | Native provider orchestration, typed backend, resource/playlist/search/thumbnail paths (source-only; actual process and HTTP/JSON adapters pending) |
| `TS3AudioBot/ResourceFactories/YoutubeDlHelper.cs` | Native format models/selection and literal yt-dlp argv counterpart (source-only; process/JSON integration pending) |
| `TS3AudioBot/Rights/CreateFileSettings.cs` | R69 source implementation complete; native_bot_values.h typed rights-file creation settings; durable write owner pending |
| `TS3AudioBot/Rights/ExecuteContext.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchApiCallerIp.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchBot.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchChannelGroupId.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchClientGroupId.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchClientUid.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchHost.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchIsApi.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchPermission.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchToken.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/MatchVisibility.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/Matcher.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/Matchers/PermCompare.cs` | Native typed matcher/context counterpart (source-only; TOML parsing, transport identity/permission collection pending) |
| `TS3AudioBot/Rights/ParseContext.cs` | Native owned rights policy parsing/compile and required data discovery (source-only; diagnostics and service wiring pending) |
| `TS3AudioBot/Rights/RightsDecl.cs` | R100 source audit advanced; native_toml.h and native_rights_policy.h actual rule/declaration parse, includes and compile; base-command wildcard correction, exact legacy TOML diagnostics pending |
| `TS3AudioBot/Rights/RightsGroup.cs` | R100 source audit advanced; native_rights_policy.h and native_rights_compiler.h scoped named group parsing, cycles, nested includes and sibling scope rules; full legacy diagnostics pending |
| `TS3AudioBot/Rights/RightsManager.cs` | R100 partial; existing native_rights_policy.h TOML compile and new native_rights_command_gate.h trusted TS/API command authorization with complete evidence, immutable evaluation and fail-closed reload; actual daemon policy source, permission acquisition and publication pending |
| `TS3AudioBot/Rights/RightsRule.cs` | R100 source audit advanced; native_rights_policy.h owns all matcher declarations, OR evaluation and evidence completeness; trusted permission/event acquisition pending |
| `TS3AudioBot/Sessions/AnonymousSession.cs` | R67 source implementation complete; native_user_sessions.h anonymous session type |
| `TS3AudioBot/Sessions/ApiToken.cs` | R67 source implementation complete; native_user_sessions.h legacy token metadata and existing TokenExpiry; no duplicate secret storage |
| `TS3AudioBot/Sessions/NativeTokenSnapshotExporter.cs` | R77 partial; native_offline_token_export.h deterministic sorted snapshot serialization with duplicate/UTF-8/tick validation and secret buffer cleansing; LiteDB offline row extraction pending |
| `TS3AudioBot/Sessions/SessionManager.cs` | R67 source implementation complete; native_user_sessions.h epoch/generation-scoped client session create/get/remove; connection owner wiring pending |
| `TS3AudioBot/Sessions/TokenManager.cs` | R75 partial; native_token_manager.h facade reuses native_token_store.h, token_expiry.h and UTC clock for durable issuance/lookup/revocation; DB conversion and expiry maintenance/live wiring pending |
| `TS3AudioBot/Sessions/UserSession.cs` | R67 partial; native_user_sessions.h bounded typed association and synchronous response callback; asynchronous service response wiring pending |
| `TS3AudioBot/Setup.cs` | R76 partial; native_setup_options.h managed CLI option parsing, exit codes and early-exit mode selection; daemon entrypoint, preflights and actual probe output wiring pending |
| `TS3AudioBot/Ts3Client.cs` | R80 partial; native_ts_client_view.h epoch-scoped complete client snapshots, presence/reconnect channel, loopback rejection, escaped message/name/badges/description/kick/move/query command builders; identity, permissions setup, upload and live command execution pending |
| `TS3AudioBot/Upgrader.cs` | R77 source implementation complete; native_db_store.h core version 0-to-1 upgrade with durable metadata write and explicit unsupported-version outcome; startup wiring pending |
| `TS3AudioBot/Web/Api/ApiCall.cs` | R75 partial; native_api_stream.h trusted-principal call metadata and anonymous factory; plaintext token intentionally not retained, typed URI/IP and live routing pending |
| `TS3AudioBot/Web/Api/DataStream.cs` | R75 partial; native_api_stream.h bounded owner-polled producer/sink with backpressure, EOF, cancellation and no text projection; HTTP response header and asynchronous adapter wiring pending |
| `TS3AudioBot/Web/Api/JsonArray.cs` | R101 source audit advanced; NativeStructuredResult owns raw JSON and independent chat display, real NativeWebApi serialization for library list/history results; exact managed wire naming and other object types pending |
| `TS3AudioBot/Web/Api/JsonEmpty.cs` | Native JSON codec/API result counterpart (source-only; HTTP integration and wire parity pending) |
| `TS3AudioBot/Web/Api/JsonError.cs` | Native JSON codec/API result counterpart (source-only; HTTP integration and wire parity pending) |
| `TS3AudioBot/Web/Api/JsonObject.cs` | Native JSON codec/API result counterpart (source-only; HTTP integration and wire parity pending) |
| `TS3AudioBot/Web/Api/JsonValue.cs` | R101 source audit advanced; NativeStructuredResult preserves raw JSON instead of stringifying at API boundary; exact wrapped scalar/CLR conversion parity pending |
| `TS3AudioBot/Web/Api/OpenApiGenerator.cs` | R78 partial; native_openapi.h explicit native command/parameter metadata, schema generation, overload deduplication, server entries and basic auth; complete command registry metadata and API publication pending |
| `TS3AudioBot/Web/Api/TimeSpanConverter.cs` | Native JSON codec/API result counterpart (source-only; HTTP integration and wire parity pending) |
| `TS3AudioBot/Web/Api/WebApi.cs` | R100 partial; native_web_api.h authenticated command adapter plus native_rights_command_gate.h rights callback for typed actual peer and immutable policy; token-dependent policy fails closed because plaintext not retained; actual HTTP owner wiring pending |
| `TS3AudioBot/Web/Model/CurrentSongInfo.cs` | Native JSON codec/API result counterpart (source-only; HTTP integration and wire parity pending) |
| `TS3AudioBot/Web/Model/PlaylistInfo.cs` | R102 source audit advanced; native_library_commands.h emits Id/Title/SongCount/DisplayOffset and bounded Items only for show; actual managed HTTP comparison pending |
| `TS3AudioBot/Web/Model/PlaylistItemGetData.cs` | R102 source audit advanced; native_library_commands.h emits Link/Title/AudioType fields, optional metadata-only link restoration; actual provider link restoration pending |
| `TS3AudioBot/Web/Model/QueueInfo.cs` | Native JSON codec/API result counterpart (source-only; HTTP integration and wire parity pending) |
| `TS3AudioBot/Web/WebServer.cs` | R80 partial; native_web_server.h API/UI enable policy, listener configuration model, web folder resolution and bounded no-follow static file reader; public listener, CORS and live routing pending |
| `TSLib/Audio/AudioInterfaces.cs` | R64 source implementation complete; native_audio_pipes.h native graph interfaces and sample model; caller wiring pending |
| `TSLib/Audio/AudioMeta.cs` | R64 source implementation complete; native_audio_pipes.h synchronous metadata views; caller wiring pending |
| `TSLib/Audio/AudioPacketReader.cs` | R64 source implementation complete; native_audio_pipes.h reuses ts_voice_payload.h parser; strict codec validation and caller wiring pending |
| `TSLib/Audio/AudioPipeExtensions.cs` | R64 source implementation complete; native_audio_pipes.h explicit Chain owner and into adapter; caller wiring pending |
| `TSLib/Audio/AudioTools.cs` | R64 source implementation complete; native_audio_pipes.h adapter to existing bounded PCM expansion; execution/parity pending |
| `TSLib/Audio/CheckActivePipe.cs` | R64 source implementation complete; native_audio_pipes.h; caller wiring pending |
| `TSLib/Audio/ClientMixdown.cs` | R68 source implementation complete; native_audio_codec_pipes.h existing PcmManagedMixdown ring adapter; graph owner wiring pending |
| `TSLib/Audio/DecoderPipe.cs` | R68 source implementation complete; native_audio_codec_pipes.h existing bounded decoder pool adapter, epoch and sender cleanup; graph owner wiring pending |
| `TSLib/Audio/EncoderPipe.cs` | R68 source implementation complete; native_audio_codec_pipes.h linked native stream, fragmentation, bitrate, sample format and forwarding; graph owner wiring pending |
| `TSLib/Audio/Opus/NativeMethods.cs` | R68 source implementation complete; native_opus_codec.h direct libopus public API and error/application equivalents; managed P/Invoke preload intentionally eliminated |
| `TSLib/Audio/Opus/OpusDecoder.cs` | R68 source implementation complete; native_opus_codec.h generic aligned PCM decoder and format, legacy no-FEC decode; linked libopus consumer wiring pending |
| `TSLib/Audio/Opus/OpusEncoder.cs` | R68 source implementation complete; native_opus_codec.h generic aligned PCM encoder, bitrate, FEC and sample format; linked libopus consumer wiring pending |
| `TSLib/Audio/PassiveMergePipe.cs` | R68 source implementation complete; native_audio_codec_pipes.h owned producer collection, single bypass, bounded merge and clipping; graph owner wiring pending |
| `TSLib/Audio/PassiveSplitterPipe.cs` | R64 source implementation complete; native_audio_pipes.h bounded synchronous fan-out; caller wiring pending |
| `TSLib/Audio/PreciseAudioTimer.cs` | R69 source implementation complete; native_timed_audio_pipe.h general byte clock; production packet clock remains separate |
| `TSLib/Audio/PreciseTimedPipe.cs` | R69 partial; native_timed_audio_pipe.h reactor-driven bounded ticks, pause/reset and sample alignment; live reactor registration pending |
| `TSLib/Audio/StaticMetaPipe.cs` | R64 source implementation complete; native_audio_pipes.h owned target configuration and synchronous metadata forwarding; caller wiring pending |
| `TSLib/Audio/StreamAudioProducer.cs` | R68 source implementation complete; native_audio_codec_pipes.h owned native istream source; nonblocking path uses existing descriptor pump |
| `TSLib/Audio/VolumePipe.cs` | R64 source implementation complete; native_audio_pipes.h gain normalization and PCM backend; caller wiring pending |
| `TSLib/Commands/CommandMultiParameter.cs` | Native owning typed command builder in ts_command_builder.h; raw/enum-option convenience and caller integration remain |
| `TSLib/Commands/CommandOption.cs` | Native owning typed command builder in ts_command_builder.h; raw/enum-option convenience and caller integration remain |
| `TSLib/Commands/CommandParameter.cs` | Native owning typed command builder in ts_command_builder.h; raw/enum-option convenience and caller integration remain |
| `TSLib/Commands/ICommandPart.cs` | Native owning typed command builder in ts_command_builder.h; raw/enum-option convenience and caller integration remain |
| `TSLib/Commands/TsCommand.cs` | Native owning typed command builder in ts_command_builder.h; raw/enum-option convenience and caller integration remain |
| `TSLib/Commands/TsCommand.gen.cs` | Native owning typed command builder in ts_command_builder.h; raw/enum-option convenience and caller integration remain |
| `TSLib/Commands/TsConst.cs` | Native generated protocol catalog / version and limits counterpart (source-only; runtime wiring and verification pending) |
| `TSLib/Commands/TsString.cs` | Existing native ts_command_text.h escape/unescape reconciled; strict UTF-8/control limits intentionally differ |
| `TSLib/ConnectionData.cs` | R81 source implementation complete standalone; ts_connection_data.h owning full/basic connection values, identity and signed-version fields, default values, SHA1/base64 protocol password and clientinit projection; Linux admission only |
| `TSLib/DisconnectEventArgs.cs` | R71 source implementation complete; ts_command_results.h typed reason and optional owned error |
| `TSLib/EventDispatcher.cs` | R71 partial; native_event_dispatch.h bounded FIFO and owner-driven dispatch; live connection executor wiring pending |
| `TSLib/Full/Book/Book.cs` | R82 partial; ts_book_projection.h epoch-scoped server/channel/client/group metadata, self/current channel, ordering/subscription and group changes; graph validation and custom conversion parity pending |
| `TSLib/Full/Book/SpecialTypes.cs` | R65 source implementation complete; ts_helper_values.h bounded typed book values; cache owner wiring pending |
| `TSLib/Full/ConnectionVoiceBinding.cs` | R98 partial; native_voice_receive_owner.h single-use binding and native_voice_transport_observer.h real transport-selected peer, attempt-scoped attachment, retirement on close/failure and authenticated voice/whisper lanes; trusted visibility/consent event adapter pending |
| `TSLib/Full/GenerationWindow.cs` | R70 source implementation complete; native_ring_queue.h generic checked window and existing ts_receive_window.h wire implementation |
| `TSLib/Full/IdentityData.cs` | R70 source implementation complete; existing ts_identity.h/.cpp Identity and IdentityOffsets reconciled; private key exports caller-owned, no cached secret strings |
| `TSLib/Full/License.cs` | R81 reconciled existing native implementations; ts_license.h/.cpp parse and hash, ts_modern_key.h/.cpp root-based Edwards chain derivation; pinned proof/time admission and stricter bounds intentionally retained; no new runtime port |
| `TSLib/Full/NetworkStats.cs` | R65 partial ts_network_stats.h and opt-in post-key UDP driver instrumentation; bounded exact-ms rate history, ping deviation and status builder; bootstrap, measured loss and automatic reply owner pending |
| `TSLib/Full/Packet.cs` | R81 source implementation complete standalone/reconciled; ts_owned_packet.h owned direction/generation/header/raw/plaintext model plus ts_packet.h wire helpers and ts_retransmit.h sealed retransmission timing; raw parsing never authenticates |
| `TSLib/Full/PacketHandler.cs` | R98 partial; existing native authenticated UDP/ACK/replay/reassembly/reliable-send pipeline plus strict authenticated voice observer with verified outer sequence, no cleartext fallback and consume-on-policy-drop; outgoing fragmentation/server listen/full managed parity pending |
| `TSLib/Full/PacketType.cs` | R70 source implementation complete; existing ts_packet.h wire enum and flags reconciled; zero flag represented by zero |
| `TSLib/Full/QuickerLz.cs` | R70 source implementation complete; existing ts_quicklz.h bounded level-1 encoder/decoder reconciled; caller output and scratch replace static shared buffers |
| `TSLib/Full/RingQueue.cs` | R70 source implementation complete; native_ring_queue.h growing generic owning queue and existing fixed command receive queue |
| `TSLib/Full/TsCrypt.cs` | R81 partial; ts_crypto_helpers.h hash/signature helpers and protocol password plus existing ts_crypto.cpp, ts_identity.cpp, ts_init_state.cpp and ts_modern_key.cpp; full managed parity audit and handshake integration remain pending |
| `TSLib/Full/TsFullClient.cs` | R98 partial; native Full client command/event adapter plus OwnedReconnect opt-in authenticated voice owner bridge through normal shared polling; hybrid correlation, trusted sender visibility and extended file-transfer/live module wiring pending |
| `TSLib/Full/TsFullClient.gen.cs` | R82 partial; ts_client_events.h generated full event set, batch/each callback sequence and Book updates; typed per-event hook integration pending |
| `TSLib/Generated/Book.cs` | R82 source implementation complete standalone; ts_book_models.h generated typed C++ value fields, collections and optional nested records from all managed Book models; runtime projection separate |
| `TSLib/Generated/M2B.cs` | R82 partial; ts_book_mappings.h generated direct field mappings and ts_book_projection.h event projection; custom limit/type/talk-power conversions and full typed projection pending |
| `TSLib/Generated/Messages.cs` | Native message schema and variant decoder in ts_message_catalog.h / ts_message_decoder.h; typed consumers, enum validation and dispatch remain |
| `TSLib/Generated/TsErrorCode.cs` | Native generated protocol catalog / version and limits counterpart (source-only; runtime wiring and verification pending) |
| `TSLib/Generated/TsPermission.cs` | Native generated protocol catalog / version and limits counterpart (source-only; runtime wiring and verification pending) |
| `TSLib/Generated/TsVersion.gen.cs` | Native generated protocol catalog / version and limits counterpart (source-only; runtime wiring and verification pending) |
| `TSLib/Helper/AsyncEventHandler.cs` | R71 partial; native_event_dispatch.h explicit completion tokens and async fan-out; shared executor wake/owner integration pending |
| `TSLib/Helper/CommandErrorExtensions.cs` | R71 source implementation complete; ts_command_results.h owned command failure, formatting, permission translation and typed result helpers; async orchestration external |
| `TSLib/Helper/DebugUtil.cs` | R66 source implementation complete; native_debug_hex.h bounded hex format/parser; invalid input explicitly rejected |
| `TSLib/Helper/LogId.cs` | R65 source implementation complete; ts_helper_values.h typed signed log identifier, formatting and hash; caller wiring pending |
| `TSLib/Helper/MissingEnumCaseException.cs` | R65 source implementation complete for C++ exception semantics; ts_helper_values.h; managed serialization intentionally absent |
| `TSLib/Helper/NativeLibraryLoader.cs` | R81 partial; ts_native_library_loader.h pinned Linux RAII loader, symbol admission and architecture folder; Windows managed path discovery intentionally omitted, integration pending |
| `TSLib/Helper/R.cs` | R66 source implementation complete; native_result.h typed result/error, maps, flatten and unwrap; explicit native ownership |
| `TSLib/Helper/SpanExtensions.cs` | Native bounded span/IO helpers (source-only; caller migration pending) |
| `TSLib/Helper/SpanSplitter.cs` | Native bounded span/IO helpers (source-only; caller migration pending) |
| `TSLib/Helper/Tools.cs` | R81 partial; ts_tools.h checked UTC Unix time, modulo/clamp, explicit enum flags, unbiased random selection and owner-local log tag; managed replacement UTF8 and diagnostic parity pending |
| `TSLib/LazyNotification.cs` | R71 source implementation complete; ts_command_results.h owned decoded notification kind/rows |
| `TSLib/MessageProcessor.cs` | R71 partial; existing ts_command_response.h and ts_notification_dispatch.h ordered response/classification plus new owning result/wait model; dependent notification correlation and query path pending |
| `TSLib/Messages/BaseTypes.cs` | Native message schema and variant decoder in ts_message_catalog.h / ts_message_decoder.h; typed consumers, enum validation and dispatch remain |
| `TSLib/Messages/Deserializer.cs` | Native message schema and variant decoder in ts_message_catalog.h / ts_message_decoder.h; typed consumers, enum validation and dispatch remain |
| `TSLib/Messages/MessageAdditions.cs` | R71 source implementation complete; ts_command_results.h typed shared channel-create ID projection |
| `TSLib/Messages/PermissionTransform.cs` | Native strong ID types / permission mapping and ordered merge counterpart (source-only; transport integration pending) |
| `TSLib/Messages/ResponseDictionary.cs` | Native message schema and variant decoder in ts_message_catalog.h / ts_message_decoder.h; typed consumers, enum validation and dispatch remain |
| `TSLib/Properties.cs` | R81 reconciled managed-only assembly metadata; existing friend/public API boundaries retained, no new public receive plugin API; native/NATIVE_ACCESS_POLICY.md |
| `TSLib/Query/TsQueryClient.cs` | R83 partial; ts_query_protocol.h bounded query greeting, LFCR/CRLF framing, one outstanding response, notifications and timeout-close; socket/secure transport and full command hookup pending |
| `TSLib/Query/TsQueryClient.gen.cs` | R82 source implementation complete standalone; ts_client_events.h generated query event set and ordered batch/each callbacks over decoded rows; live transport hookup pending |
| `TSLib/Scheduler/DedicatedTaskScheduler.cs` | R81 partial; ts_owner_scheduler.h bounded cross-thread posting, owner-polled timer/task dispatch, cleanup admission; no per-bot thread, .NET async task/future equivalence and reactor wiring pending |
| `TSLib/Scheduler/DispatcherHelper.cs` | R81 source implementation complete standalone; ts_owner_scheduler.h dispatcher title/log ID formatting |
| `TSLib/Scheduler/TickWorker.cs` | R81 source implementation complete standalone; ts_owner_scheduler.h generation-safe positive-interval timer creation/enable/disable/update/removal and monotonic dispatch |
| `TSLib/TsBaseFunctions.FileTransfer.cs` | R83 partial; ts_file_transfer.h bounded owner-driven upload/download data transfer, key prefix, byte-count and optional MD5, cancel/deadline; trusted peer socket, stream lifetime, resume negotiation and stats hookup pending |
| `TSLib/TsBaseFunctions.cs` | R83 partial; ts_base_requests.h concrete shared client/channel/group/file commands, hybrid descriptors and typed decoding over existing builders; remaining wrappers/permissions and full transport routing pending |
| `TSLib/TsBaseFunctions.gen.cs` | R83 partial; ts_base_requests.h generic typed/void/hybrid request and response adapters with ts_client_events.h common event sets; raw dictionary and live routing integration pending |
| `TSLib/TsDnsResolver.cs` | R83 partial; ts_dns_resolver.h numeric IPv4/IPv6 parsing, system address/SRV worker lookup, bounded cache and nickname/TSDNS policy callbacks; concrete nickname/TSDNS transports, SRV weighting and worker wiring pending |
| `TSLib/TsEnums.cs` | Native generated protocol catalog / version and limits counterpart (source-only; runtime wiring and verification pending) |
| `TSLib/TsPermissionHelper.cs` | Native strong ID types / permission mapping and ordered merge counterpart (source-only; transport integration pending) |
| `TSLib/TsVersion.cs` | Native generated protocol catalog / version and limits counterpart (source-only; runtime wiring and verification pending) |
| `TSLib/Types.cs` | Native strong ID types / permission mapping and ordered merge counterpart (source-only; transport integration pending) |
| `TSLib/Types.gen.cs` | Native strong ID types / permission mapping and ordered merge counterpart (source-only; transport integration pending) |
| `TSLib/WaitBlock.cs` | R71 partial; ts_command_results.h owner-driven deadline and answer/notification completion; trusted request correlation and executor integration pending |
| `TSLib/dnc2_compat/Extensions.cs` | R66 source implementation complete; native_compat_values.h duration division and dictionary removal |
| `TSLib/dnc2_compat/Range.cs` | R66 source implementation complete; native_compat_values.h checked from-end indexes, ranges, borrowed slices and copies; managed covariance not applicable |
| `conformance/audio_timing/Managed.cs` | R95 source test port/reconciled; conformance/audio_timing/native.cpp existing corresponding 20-position common-domain trace; managed/native trace comparison retained, not executed |
| `conformance/pcm_merge/Managed.cs` | R95 partial test coverage; native/tests/pcm_merge_abi_tests.cpp new all six scenario sets over actual PassiveMergePipe and independent scalar output/canary/metadata oracle; native corrected span offset and cross-language comparison pending |
| `conformance/pcm_mixdown/Managed.cs` | R95 source test port/reconciled; conformance/pcm_mixdown/native.cpp existing bounded corpus W/R parser, same 8 senders, stereo little-endian writes, canaries and output trace; managed comparison not executed |
| `conformance/playback_commands/Managed.cs` | R102 partial test coverage; native_playback_coordinator_tests.cpp actual graph/manager paired tickets, deferred EOF, fresh retry and once-only durable publication; full managed worker/HTTP/process races pending |
| `conformance/playback_commands/Shims.cs` | R96 partial test coverage; native/tests/managed_playback_lifecycle_reference_tests.cpp narrow owned test source and explicit ticket completion replaces fake CLR metadata/owner seams; external asynchronous HTTP/process/scheduler fixture coverage pending |
| `conformance/stream_generation/Managed.cs` | R96 partial test coverage; native/tests/managed_playback_lifecycle_reference_tests.cpp actual StreamGeneration, PlaybackSourceSlot retained-reader retirement, stale publication, EOF/retry policy, and graph event fencing; real pending process/ICY/seek races and full 11-case parity pending |
| `conformance/stream_generation/Shims.cs` | R96 partial test coverage; native/tests/managed_playback_lifecycle_reference_tests.cpp deterministic generation and ownership fixtures replace a subset of managed process/network seams; complete native async fake transport harness pending |
| `validation/ValidationBuildData.cs` | R95 source test port/reconciled; validation/native_build_data.h isolated exact validation identity and native/tests/managed_service_reference_tests.cpp identity assertions; not included by normal service |

## R40 source continuation

Native command filtering/group selection and generic LRU/timed caches added. Exact UTF-16 comparison, ASCII IC3 and ASCII prefix behavior; Unicode fuzzy/culture parity remains open. Empty candidate set fails safely; no handler executes. Cache capacity and monotonic expiry are explicit design deviations; no cache is wired into the production path. Source fixtures registered in CMake, not executed. No runtime or deployment change.

## R41 source continuation

Typed C++ rights declaration compiler links scope-aware group resolution, cycle rejection, normalized wildcard rule masks and inherited/sibling evaluation in the R38 NativeRightsTree. It rejects ambiguous namespace wildcard expansion, malformed/unknown rights, group wildcards and conflicting group declarations rather than broadening permissions or silently discarding denies. These are explicit conservative deviations requiring compatibility review. The strict TOML parser, trusted matcher context and daemon integration remain open. No execution or release. The cache fixture now explicitly links Threads.

## R42 source-only continuation

Owner instruction: no test execution, compilation, benchmarking or runner dispatch during conversion. Native resource and playback metadata values, bounded playlist editing, playlist API data and incremental M3U reader added; source only. UTF-16 fields preserve managed indices, except title truncation avoids a dangling high surrogate. File cleanup delegates to a trusted scratch owner; M3U handles fragmented input and BOM explicitly, enforces finite limits and delegates URI validation. Persistence, JSON codec, live owner wiring and compatibility remain incomplete. No tests added or executed in this tranche.

## R43 source-only continuation

Native command execution now composes R39 AST and R40 group filtering: immutable registration tree, canonical command-right checks, complexity budget, typed errors/results, nested evaluation, lazy cached arguments, tail strings and alias scopes restored with RAII. Registration uses explicit handlers instead of reflection. Alias rights are additionally required, group traversal consumes budget and numeric/object name coercion is not enabled. Overload binding, asynchronous dependency resolution, concrete MainCommands, alias argument command, API and daemon integration remain open. No build, test, runner dispatch, deployment or new test files.

## R44 source-only continuation

Native history state preserves record IDs, first invoker, play count, last-play UTC ticks, legacy resource key, rename/removal and version-zero resource type migration. It implements typed title/UID/time filtering (the current managed Search constructs but never applies these predicates), explicit bounded deleted-ID reuse, overflow and legacy-key collision refusal. This is a storage-independent domain model, not an installed persistent replacement. Durable transactions, LiteDB export/import, full Unicode folding, formatter/TeamSpeak lookup and owner integration remain open. No build, test, runner dispatch or release.

## R45 source-only continuation

Native rights context and typed matcher evaluation now cover host, bot, client UID, server/channel groups, API principal type, normalized IP, token, visibility and resolved TeamSpeak permission comparisons. Configured empty fields differ from missing fields; malformed matchers invalidate the full evaluation. Missing API provenance fails closed, API token/IP matching requires an authenticated API context, and duplicate resolved permission IDs are rejected. The result is intended for the R38 tree after R41 normalization; TOML parsing, actual trusted context acquisition and daemon/dispatcher wiring remain open. No build, test, runner dispatch or release.

## R46 source-only continuation

Native resolver registry implements resource/by-ID, playlist, restore-link, search and thumbnail capabilities, stable matching certainty and explicit type selection. It preserves the first OnlyIfLast fallback and all Always candidates, with cancellation/deadline and explicit admission boundaries. Provider implementations (Media, YouTube, SoundCloud, Twitch, Bandcamp), full asynchronous integration, URI policy and error/localization parity remain open. No build, test, runner dispatch or release.

## R47 source-only continuation

Native YouTube/yt-dlp data structures, codec/format ranking, HLS detection, metadata mapping and literal argv construction. Explicit executable pinning, ignore-config, no shell and rejection of missing URL/invalid bitrates are conservative changes; implicit runtime discovery, process execution, JSON decoding, provider orchestration and full duration parity remain open. No build, test, runner dispatch or release.

## R48 source-only continuation

Native YouTube provider composes the resource registry, format ranking, direct/auto/streaming fallback, metadata, owned scratch cleanup, URL/ID/timestamp parsing, playlists, search and thumbnails. Only explicit YouTube hosts and bounded identifiers are accepted; short-video links added. Backend process, HTTP, JSON, public API-key pagination and worker integration are not implemented here. Callback admission is not a substitute for endpoint or filesystem policy. No test, build, runner dispatch or release.

## R49 source-only continuation

Native Bandcamp, SoundCloud and Twitch provider orchestration, typed response models, strict link matching, ID restoration, title/track metadata, SoundCloud playlist and extractor fallback, thumbnails and Twitch audio-only stream selection. Old embedded provider client IDs and insecure HTTP manifest requests are not copied; authorized backend HTTP/HTML/JSON extraction and credential configuration remain required. No claim of present-day provider interoperability. No build, test, runner dispatch or release.

## R50 source-only continuation

Native media provider implements local/remote resource selection, playlist/directory flow, MIME/extension selection, ICY metadata state, embedded artwork and fallback probing. It uses typed admitted backend interfaces rather than the legacy pathname prefix checks. Actual filesystem/HTTP probe, ID3 and PLS/WPL/ZPL parsing backends and service integration remain open; provider source code does not establish a working end-to-end media path yet. No build, test, runner dispatch or release.

## R51 source-only continuation

Native typed configuration tree, bounded path/wildcard/index selection, schema validation, scalar-to-array conversion, default/inherited/local values and atomic in-memory patch publication. Secret fields require an administrative file path and are omitted from ordinary snapshots. Existing config_value.h retained. Actual TOML/JSON decoding, dynamic alias creation, inherited change propagation and durable file operations remain open. No build, test, runner dispatch or release.

## R52 source-only continuation

Explicit root and bot configuration schema replaces reflective property discovery, preserving managed keys and defaults across connection, identity, audio, reconnect, history, events, web, paths and YouTube. Secret classification and conservative numeric range checks are deliberate; uint64 signed legacy representation, empty tables, time validation, password hashing, cross-field constraints and serialization remain open. No build/test/runner dispatch.

## R53 source-only continuation

Native bounded JSON parser/writer supports strict UTF-8/UTF-16 conversion, Unicode surrogate validation, signed/unsigned integers, finite floats, arrays and objects. Rejects duplicate keys, malformed escapes and over-limit input. API result/error/empty bodies and current song, playlist and queue JSON models added; exact wire order, TimeSpan rounding, error details and HTTP integration remain open. No build/test/runner dispatch.

## R54 source-only continuation

Native playlist version-3 codec with resource JSON field names, legacy percent-decoded rs rows, UTF-8 conversion and bounded parse/write. Queue manager combines existing LFSR/cursor logic with loop and manual navigation. Three shuffle references reconciled against existing C++ rather than counted as new ports. Named playlist file ownership, persistence, random-seed ownership, listed shuffle and exact error behavior remain pending. No build/test/runner dispatch.

## R55 source-only continuation

Native typed dependency registry, parent scopes, hidden parent modules, null registry and explicit dependency graph construction with staged publication. Native span splitting/trimming/slicing/copying and bounded IO budget helpers added. Reflection is intentionally replaced by explicit factories; property injection, service-specific startup and callers remain open. No build/test/runner dispatch.

## R56 source-only continuation

Native color optimization, text modifiers, BBCode nesting, indexed format arguments, UTF-8-aware message splitting and history token-budget formatting. Deliberate departures: close nested tags, reject malformed UTF-8/NUL, count actual escaped UTF-8 bytes and enforce limits even for short input; managed formatting and default history message localization remain open. No build/test/runner dispatch.

## R57 source-only continuation

Native TOML subset parser covers ordinary/quoted/dotted keys, tables, arrays of tables, inline tables, multiline arrays, comments, escaped and literal single-line strings, booleans and decimal numbers. Config flattening follows the admitted schema, including alias tables; unknown nonempty fields rejected. Unsupported TOML date/time, multiline strings, other numeric bases, exact table-declaration restrictions, and comment-preserving writes remain open. No build/test/runner dispatch.

## R58 source-only continuation

Native rights policy connects R57 TOML tree, R41 compiler and R45 matcher evaluation. Parses add/deny/include, nested rules/groups, all matcher families, strict typed permission expressions and visibility, with injected IP and permission-name mapping. The policy owns all borrowed strings, computes required TS context fields and fails closed on unknown keys and absent provenance. No default-policy generation, reload owner, registered command integration or live rights claims. No build/test/runner dispatch.

## R59 source-only continuation

Generated native catalog from pinned managed sources: 23 enums, 197 error entries, 250 logical permission entries, 144 historical version records and 23 protocol limits. Includes name/description lookup, build selection and a caller-supplied mandatory signature verifier. Logical permission ordinals must not be used as dynamic server IDs. Existing native transport types remain separate until owner integration. No build/test/runner dispatch.

## R60 source-only continuation

Native strongly typed Client/Channel/Group IDs, JSON numeric/string decoding, UID syntax validation and channel path helper. Dynamic server permission ID mapping is separated from logical enum ordinals, with ordered permission overview folding based on the managed precedence implementation. Unknown/duplicate mappings reject rather than map to zero. No claim of live protocol interoperability. No build/test/runner dispatch.

### R61 — Owning typed protocol command builder

- Native typed scalar/optional/multi-column parameters, explicit options, owned values, bounded wire generation and response expectation using the existing native lexical layer. Raw command bypass and automatic enum-flag option expansion remain outside this port. Existing TsString wire escaping reconciled. No build or test run.

### R62 — Generated native message catalog and decoder

- Extracted 226 message schemas, 1226 field converters and 216 directional wire routes from the managed source. Native schema-based variant decoding, explicit permission transform, shared-prefix propagation and raw response dictionaries. Missing fields stay absent; invalid known values reject, unlike permissive managed defaults. Date/duration values retain wire units and enum values retain their numeric representation; typed consumers, enum validation, transport/event integration and parity are pending. No build or test run.

### R63 — Audio metadata, volume, listed shuffle and diagnostic models

- Implemented logarithmic human volume mapping in the native audio pipeline, stable seeded listed shuffle with the legacy subtractive random algorithm, bounded endian/syncsafe reads, ID3v1/v2.2/v2.3/v2.4 title and artwork decoding with an admitted media-probe adapter, and diagnostic level/message JSON models.
- Listed shuffle is an alternate algorithm, not a change to the default LFSR. The 1000-item bound, strict syncsafe/truncated input rejection, UTF-16 BOM handling, corrected v2.2 frame accounting and rejection of transformed/extended ID3 frames are deliberate. Descriptor acquisition and media integration, diagnostics owner wiring and compatibility validation are still pending. No C# removals.
- Inventory: 392 reference paths; 143 with native source coverage (36.48%), 249 unmapped. Of the 6 newly mapped paths, 5 have source-complete standalone implementations and 1 is partial. The 137 earlier mapped rows mix full and partial implementations without a uniform completeness audit; no claim that 143 are complete. No build, test, benchmark, runner dispatch, merge or release.

### R64 — Native synchronous audio graph and target selection

- Added bounded native metadata/graph interfaces, mono expansion adapter, active filter, volume pipe, stall cooldown, static metadata, packet reader, fan-out and explicit chain ownership. Added voice target subscription state and snapshot selection for the existing immutable PlaybackVoiceSink destinations. Exposed human volume on NativePlaybackSession; made the seeded shuffle arithmetic explicitly unchecked 32-bit compatible.
- Graph callbacks are serialized and borrow spans only during the call; no implicit lifetime, cycle or concurrent graph mutation handling. Splitter capped at 32 sinks and PCM scratch at 1 MiB. Managed CloneMeta has no implemented behavior, and metadata remains shared between synchronous consumers. Nonfinite gain, malformed payload and invalid target counts reject. Temporary channel semantics follow the documented interface rather than the inverted legacy implementation. Dynamic target reattachment and final application wiring remain pending.
- Inventory: 392 reference paths; 155 with native source coverage (39.54%), 237 unmapped. Of 18 paths newly mapped in R63-R64, 15 source-complete standalone implementations and 3 partial. Earlier 137 remain mixed and require a completeness audit. No build, test, benchmark, runner dispatch, merge or release; C# sources retained.

### R65 — Network statistics and typed caller/event models

- Implemented packet kind classification, saturating total counters, bounded 4096-event windows per direction, 60-sample ping history, sample deviation and typed setconnectioninfo generation. Optional caller-owned recorder integrated into accepted post-key UDP sends and admitted receive outcomes; no allocation on disabled path. Ping is recorded when the owner consumes the diagnostic RTT. Incomplete windows reject status generation; packet loss is omitted unless explicitly measured. Bootstrap accounting, automatic server-request response and final ownership are pending. These diagnostic counters never authorize traffic.
- Added typed log IDs, native exception/book value models, invoker/client call and playback events, plus a dispatcher complexity-budget adapter. Rights context must originate from a trusted event; no automatic skip-rights bypass. Native UTC milliseconds in talk-power model and explicit source generation IDs require wire/owner adapters. No managed exception serialization.
- Inventory: 392 reference paths; 165 with native source coverage (42.09%), 227 unmapped. Of 28 newly mapped paths in R63-R65, 23 source-complete standalone implementations and 5 partial. Earlier 137 remain mixed and require a completeness audit. No build, test, benchmark, runner dispatch, merge or release; C# sources retained.

### R66 — Native command binding and foundational values

- Implemented explicit command and usage metadata, command bags, applied arguments, deterministic overload priority and probe-first selection with shared lazy arguments and missing-context precedence. The handler is invoked once after a successful probe; errors from an executed handler do not trigger another handler. Full parameter conversions, advanced wrapped results and command-owner integration remain pending. Public JSON property projection replaces unrestricted reflection; the owner supplies the admitted object.
- Added typed success/error results, maps/flatten, checked range and duration helpers, dictionary removal and bounded hex diagnostics. C++ value/lifetime rules replace managed covariance, implicit result conversions and null defaults. No build/test execution.
- Inventory: 392 reference paths; 176 mapped (44.90%), 216 unmapped. R66 maps 11 paths (7 source-complete standalone, 4 partial); cumulative R63-R66 30 source-complete standalone and 9 partial, earlier 137 mixed. No runner dispatch, merge or release; C# sources retained.

### R67 — Native session ownership and linked plugin lifecycle

- Implemented typed session associations, response callback state, anonymous sessions and per-connection epoch/client-generation handles to prevent stale client ID reuse. Session counts and keys are bounded; values remain caller-controlled. Response execution is synchronous for now and must be adapted to the native service owner. Token metadata uses the existing checked expiry policy; new token issuance remains with the native store.
- Added linked native plugin interfaces, metadata, explicit factories, core/bot/command scope, owned instances, lifecycle failure cleanup, transactional command publication/removal contract, lookup, enable/disable, per-bot teardown and status formatting. The publication owner must revoke and quiesce handlers before shutdown; no dynamic module ABI, filesystem discovery, resolver plugin loading or CLR is introduced. Existing managed plugins are retained and not yet ported. Explicit shutdown is mandatory; destruction with live registrations is fail-fast. Plugin callbacks must be serialized, non-reentrant and publication exceptions must leave the registry unchanged.
- Inventory: 392 reference paths; 188 mapped (47.96%), 204 unmapped. R67 maps 12 paths (6 source-complete standalone, 6 partial); cumulative R63-R67 36 source-complete standalone and 15 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R68 — Linked Opus codec and PCM graph completion

- Implemented native EncoderPipe with bounded fragmentation, bitrate, reset and terminal downstream failure; DecoderPipe reuses the bounded per-sender decoder pool with epoch lifecycle and explicit cleanup. Added generic libopus encoder/decoder wrappers for all supported sample rates, direct bitrate/FEC controls and aligned PCM. No managed codec fallback or P/Invoke loader.
- Added owned blocking stream producer, owned passive merge collection using existing PCM accumulation and clipping, and client mixdown using the existing bounded stereo ring mixer. Single-source metadata passes through; multi-source reads retain the legacy 4096-byte limit, reject odd lengths and avoid the legacy nonzero-offset bug. Graph mutation is serialized, sources/sinks must not reenter, decoder admission and actual live graph ownership remain separate. Partial mixer input must not be retried wholesale. Generic libopus wrapper requires the existing libopus headers/library; no new build target or production wiring yet.
- Inventory: 392 reference paths; 200 mapped (51.02%), 192 unmapped. R68 maps 12 paths (10 source-complete standalone, 2 partial); cumulative R63-R68 46 source-complete standalone and 17 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R69 — Native timed graph and generation-safe playback sources

- Added general PCM byte timer and bounded reactor-driven timed pipe without a new thread per bot. Explicit monotonic time, checked format/byte count, pause/reset and no zero-read spin. The transport-accepted production packet clock remains unchanged; graph scheduling and async source integration remain pending. A failed downstream write terminates the current timed pipe; no wholesale retry.
- Added atomic immutable playback source snapshots with stale publication/retirement rejection, typed source interfaces and owned generic stream source with single EOF notification. Lifecycle changes allocate snapshots; ordinary reads do not allocate, but atomic shared_ptr need not be lock-free. Source cleanup and seek orchestration remain explicit owner responsibilities. Also ported path/limit constants, localized string, exception and rights settings. Reconciled the already-implemented SpawnAdmissionGate; no duplicate implementation.
- Inventory: 392 reference paths; 212 mapped (54.08%), 180 unmapped. R69 maps 12 paths (11 source-complete standalone or reconciled, 1 partial); cumulative R63-R69 57 source-complete standalone/reconciled and 18 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R70 — Native receive ownership and protocol containers

- Implemented native endpoint snapshots, epoch and strict outer-sequence admission, separate authenticated/cleartext lanes, explicit sender visibility, saturating rate credit, serialized native mix ownership and single-use binding. Default rejects cleartext. No automatic voice subscription, recording or loopback. Existing observer does not carry the full outer sequence; trusted transport adapter and live lifecycle wiring remain pending. Failed or partially accepted codec input is never retried. Explicitly admitted sender only; authentication remains the transport's responsibility.
- Added generic generation window and bounded growing ring queue with deterministic cleanup; existing fixed command path remains unchanged. Reconciled packet enum, native identity and QuickLZ equivalents; native bounds and no secret-string cache are deliberate. Generic queue caps at 65536 entries and requires nothrow movable values. No runtime execution.
- Inventory: 392 reference paths; 221 mapped (56.38%), 171 unmapped. R70 maps 9 paths (7 source-complete standalone/reconciled, 2 partial); cumulative R63-R70 64 source-complete standalone/reconciled and 20 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R71 — Native command completion and event dispatch

- Added owned command errors with checked unescaping and logical permission translation, typed disconnect/notification values, first-result and channel-create projections. Added owner-driven wait block with deadline and distinct response/notification completion. Do not reproduce unsafe type-only broadcast of dependent notifications: trusted request-specific correlation remains an explicit integration requirement. Existing exclusive ordered response lane is unchanged.
- Added bounded serialized event queue and asynchronous completion-token fan-out without one thread per event/bot. Existing executor must schedule work and wake on completion; no executor integration yet. Added native JSON configuration interface with string mode and compact deterministic serialization; added bounded AST diagnostic formatting without altering parser acceptance. Caller owns event payload size, scheduling and lifetimes.
- Inventory: 392 reference paths; 231 mapped (58.93%), 161 unmapped. R71 maps 10 paths (5 source-complete standalone, 5 partial); cumulative R63-R71 69 source-complete standalone/reconciled and 25 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R72 — Native FFmpeg argument and process boundary

- Ported URL, ICY and HLS argv construction including legacy seek placement and quoted administrator-option tokenization. No shell, no user-controlled custom options. Caller must admit actual resource URL and cookie configuration. Native argument limits apply at start.
- Added linked native process/session owner with move-only descriptors, one-shot start, explicit duration poll and cleanup fence. No managed fallback or duration-observer thread. Fence covers this adapter, not independent legacy/ABI call sites; global lifecycle integration and deployment/library verification remain pending. Existing native process quota and supervisor retained.
- Added producer recovery/seek/HLS position policy, preserving single recovery before new PCM and rejecting retry for HLS. HTTP and ICY lifecycle wiring, source events and live factory integration remain partial.
- Inventory: 392 reference paths; 236 mapped (60.20%), 156 unmapped. R72 maps 5 paths (3 source-complete standalone, 2 partial); cumulative R63-R72 72 source-complete standalone/reconciled and 27 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R73 — Native system monitoring, stats and playlist configuration

- Added bounded Linux platform identification without shell processes and direct CPU/RSS sampling using process clock and procfs; fixed 60-sample history, no monitor thread. Build version/branch/hash injection and live reporting remain pending.
- Added bounded owner-local per-factory usage counters and elapsed playback accounting. No implicit stats upload or persistence; aggregate DB and explicit opt-in upload integration remain pending. Added native JSPF parser/writer and bounded interactive CLI prompts. JSPF metadata is decoded as a single-entry object per item, matching the legacy writer; malformed input rejected. CLI uses line input and cancels on EOF/oversized line; async setup remains pending.
- Inventory: 392 reference paths; 241 mapped (61.48%), 151 unmapped. R73 maps 5 paths (2 source-complete standalone, 3 partial); cumulative R63-R73 74 source-complete standalone/reconciled and 30 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R74 — Native localization catalog, YouTube response models and command helpers

- Embedded all 291 managed default resources and generated matching named accessors. Added bounded data-only JSON pack publication and explicit per-owner culture selection, parent fallback and invariant default lookup. No managed DLL loading; conversion and external acquisition of historical translation assemblies and application wiring remain pending. The native culture syntax check is not a full CultureInfo registry.
- Added all legacy YouTube API/player response DTOs with strict typed JSON decoding, optional values and bounded arrays, retaining the old misspelled height key as fallback. No network calls; existing yt-dlp provider unchanged. Added owner-local lazy injector filter selection and native command result text projection, preserving error results; asynchronous command and culture-sensitive object formatting remain partial.
- Inventory: 392 reference paths; 246 mapped (62.76%), 146 unmapped. R74 maps 5 paths (3 source-complete standalone, 2 partial); cumulative R63-R74 77 source-complete standalone/reconciled and 32 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R75 — Native text utilities, token manager and API stream boundary

- Ported common text/seed/filename/byte utilities and bounded duration parsing (ordered simple units, digital and XML duration); random tokens use unbiased OpenSSL sampling. Native limits reject oversized values instead of reproducing managed overflow behavior. Unicode regex/JSONPath, resource discovery, async log adapters and exact extreme-duration compatibility remain pending.
- Added TokenManager facade using the existing durable single-owner store and checked UTC expiry arithmetic. Only committed issuance returns a UID:token string; owner must cleanse it. No plaintext token logging or automatic deletion during lookup. Existing native 64-hex token format retained, no duplicate persistence backend. LiteDB import and expiry maintenance remain pending.
- Added bounded API call metadata from admitted principals (no retained plaintext token) and owner-driven response streaming with partial sink consumption, backpressure, cancellation and EOF. No HTTP framing integration or per-stream thread.
- Inventory: 392 reference paths; 251 mapped (64.03%), 141 unmapped. R75 maps 5 paths (5 partial); cumulative R63-R75 77 source-complete standalone/reconciled and 37 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R76 — Native configuration persistence and startup options

- Implemented native TOML serialization over the admitted configuration schema, root/profile open/create/save/copy/delete and inherited bot defaults/cache. Directory-relative no-follow opens, bounded regular file reads and atomic staging publication; explicit uncertain result after failed durability sync. The trusted owner must serialize changes. Delete does not recursively remove unrelated profile files; caller owns directory selection. Unknown legacy keys, TOML comment preservation, full syntax and live integration remain pending.
- Added explicit offline layout upgrade from bot_NAME.toml to NAME/bot.toml with case-insensitive filename pattern, safe names, no-overwrite Linux rename and per-file outcomes. No migration invoked. Added managed startup option parser and exit/mode model; no actual probes or daemon startup invoked.
- Inventory: 392 reference paths; 254 mapped (64.80%), 138 unmapped. R76 maps 3 paths (1 source-complete standalone, 2 partial); cumulative R63-R76 78 source-complete standalone/reconciled and 39 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R77 — Native pinned image, offline token serialization and document metadata

- Ported optional pinned image validation for Linux x64/arm64: independently supplied SHA-256, regular bounded file, owner and write-mode admission, before/after identity and held-FD symbol loading. Native linked FFmpeg service unchanged. The trusted launcher must protect the immutable inode and dependent libraries; owner lifetime must cover all borrowed symbols. No image loaded in this stage.
- Added native offline token snapshot serializer with exact header, ordinal UTF-16 UID ordering, strict credential/expiry validation and cleansed output ownership. Existing native snapshot reader/store retained. Actual LiteDB extraction is still absent; no credentials or production files accessed.
- Added bounded native document store (dedicated private directory, owner lock, versioned JSON, atomic whole-document replacement, CRUD and metadata) and core version 0-to-1 upgrade. This is not a LiteDB reader or a high-throughput history database; indexed collections, migration and live integration remain pending. No DB opened or upgraded in this stage.
- Inventory: 392 reference paths; 258 mapped (65.82%), 134 unmapped. R77 maps 4 paths (2 source-complete standalone, 2 partial); cumulative R63-R77 80 source-complete standalone/reconciled and 41 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R78 — Native player graph, playback queue and API documentation

- Added generic linked native player graph using existing PCM mixer, timed pipe, gain, stall and Opus encoder. Source tickets reject stale starts; owner-polled callbacks and deferred mix retirement avoid source destruction during reads. Existing production transport-accepted packet clock remains independent. Actual asynchronous FFmpeg source startup, transport ownership and cleanup integration remain pending.
- Added owner-driven play queue state with bounded retries, generation-scoped resolution/start/after hooks, deferred natural EOF and resource updates. Worker dispatch, source stop/temporary-file cleanup, event fanout and usage stats wiring remain explicit owner responsibilities. No runtime execution.
- Added OpenAPI generation from explicit admitted command metadata with basic auth, server entries, typed parameters/returns and first-overload deduplication. No endpoint exposed; complete metadata and publication pending. Added read-only native document probe, not a LiteDB compatibility claim.
- Inventory: 392 reference paths; 262 mapped (66.84%), 130 unmapped. R78 maps 4 partial paths; cumulative R63-R78 80 source-complete standalone/reconciled and 45 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R79 — Bot event policy, core lifecycle and command API

- Added serialized bot script deadlines and quiz description policy, autorun configuration selection over the existing generation-safe bot registry, and explicit module lifecycle sequencing with pending cleanup retention. No daemon composition changes. Added a concrete command subset (print, clear, pause, random on/off, repeat off/one/all, seek) using native queue/player; full managed command coverage remains pending.
- Added trusted-transport-only API command execution with Basic authentication, AST value decoding after parsing, bounded complexity and explicit rights checks. No listener, streaming or live command context wiring. Added AST dispatch entry to avoid reparsing decoded values as command syntax. Native scalar JSON response only.
- Reconciled two identical C# assembly visibility attributes as managed-only metadata, not newly ported runtime implementations. Native access policy recorded separately.
- Inventory: 392 reference paths; 269 mapped/reconciled (68.62%), 123 unmapped. R79 covers 5 partial paths plus 2 managed-only metadata reconciliations; cumulative R63-R79 82 source-complete standalone/reconciled and 50 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R80 — Remaining bot-facing source paths

- Added epoch-scoped bot client snapshot and presence policy with escaped TS command construction, native web enable/bind planning and bounded directory-relative static serving. No permission grants, socket listener or runtime routing was invoked. Existing transport/lifecycle stays sole owner.
- Added optional libcurl worker request adapter with explicitly approved numeric address per hop, TLS certificate verification, response caps, cancellation and redirect restrictions (GET only; no HTTPS downgrade or forwarded arbitrary credentials). Added optional MagickWand raster resize and JPEG/GIF encoding, requiring independently admitted installed policy and startup resource limits. Both dependencies and owner integration remain unqualified; no network/image operation performed.
- Inventory: 392 reference paths; 273 mapped/reconciled (69.64%), 119 unmapped. R80 maps 4 partial paths; cumulative R63-R80 82 source-complete standalone/reconciled and 54 partial, earlier 137 mixed. All TS3AudioBot reference paths now have a mapping or explicit managed-only reconciliation; this is NOT complete migration or parity. No build, test, runner dispatch, merge or release; C# sources retained.

### R81 — TSLib scheduler, connection models and cryptographic helper reconciliation

- Ported owner-polled scheduler and generation-safe timers with bounded task posting and no dedicated bot thread; scheduler integration and managed async task equivalence remain pending. Added connection configuration ownership, protocol password hashing and clientinit field projection, native helper values, signed-version verification and owned packet model. Existing transport trust/retransmission and cryptographic activation gates remain unchanged.
- Reviewed existing license parsing and mathematical key derivation against the managed source; counted this as reconciliation, not newly authored code. Native proof/time/pin admission and stricter bounds retained. Added pinned Linux library loader; no Windows discovery or unpinned fallback. Reconciled TSLib assembly visibility metadata without widening receive APIs.
- Inventory: 392 reference paths; 283 mapped/reconciled (72.19%), 109 unmapped. R81 covers 4 standalone implementations, 4 partial paths, 1 prior native implementation reconciliation and 1 managed-only metadata reconciliation; cumulative R63-R81 88 source-complete standalone/reconciled and 58 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R82 — TSLib Book models and generated notification dispatch

- Generated 11 native Book value records (214 fields), 176 direct M2B assignments, and event sets for 73 full-client and 14 query notifications from the retained C# files. Added an owner-local epoch-scoped Book projection with ordering, subscription, client/group and connection metadata, and batch/each event callbacks. Projection is not an authorization source. Custom limit/type/talk-power conversion, graph validation, typed projection and live hookup remain pending.
- Inventory: 392 reference paths; 288 mapped/reconciled (73.47%), 104 unmapped. R82 covers 2 standalone implementations and 3 partial paths; cumulative R63-R82 90 source-complete standalone/reconciled and 61 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R83 — Query protocol, DNS and bounded file transfer

- Added serialized ServerQuery framing with handshake, one outstanding response, notification decode and connection abandonment on command timeout. Added shared command descriptors and concrete client/channel/group/file/query wrappers. TCP/TLS/SSH admission and live routing remain pending.
- Added system DNS and SRV worker resolution with endpoint admission, bounded cache keyed by default port and optional trusted nickname/TSDNS backends. No lookup performed. Added bounded upload/download data pump, transfer-key prefix, exact byte limits, optional MD5, cancellation and timeout. Actual peer-bound transfer sockets and resume/stats wiring pending.
- Qualified generated Book Server type to avoid name shadowing. Inventory: 392 reference paths; 293 mapped/reconciled (74.74%), 99 unmapped. R83 maps 5 partial paths; cumulative R63-R83 90 source-complete standalone/reconciled and 66 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R84 — Full client owner adapter and packet transport reconciliation

- Reviewed PacketHandler responsibilities against the existing UDP/session/reliable-send, authenticated receive/replay, ACK, command reassembly, retransmission, RTT and keepalive implementation. Added pre-admission optional diagnostics binding to the existing owner. This is partial reconciliation, not a new complete transport: outgoing fragmentation and server listen are not ported.
- Added Full client adapter borrowing the sole authenticated connection owner, with attempt-scoped Book/event dispatch and copied tracked response completion. Only admitted single-row non-hybrid commands are submitted; hybrid completion requires request-specific correlation and is not guessed from event type. No replacement sender/counter or new public plugin receive API. Query command-buffer cleansing and notification admission tightened.
- Inventory: 392 reference paths; 295 mapped/reconciled (75.26%), 97 unmapped. R84 covers 2 partial paths, including prior transport reconciliation. Cumulative R63-R84 90 source-complete standalone/reconciled and 68 partial, earlier 137 mixed. All TS3AudioBot and TSLib paths have a documented mapping/reconciliation, not full parity. No build, test, runner dispatch, merge or release; C# sources retained.

### R85 — Ranking plugin value models, service contracts and persistence

- Ported all 24 TSUser persisted fields and the 46 historical rank thresholds, message templates and profile constants. The inherited channel/group IDs are historical defaults only; no plugin is enabled and no server permissions or groups are changed.
- Added seven callback/value service contracts, typed NativeDbStore-backed user CRUD with explicit storage errors, data-only localization packs with both managed fallback behaviors, and a sealed authorized command registry. No managed LiteDB import, live plugin composition, or asynchronous service implementation claimed. Interface migrations count as contracts, not implementations of the consuming services.
- Inventory: 392 reference paths; 309 mapped/reconciled (78.83%), 83 unmapped. R85 covers 11 standalone implementations/contracts and 3 partial paths; cumulative R63-R85 101 source-complete standalone/reconciled and 71 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R86 — Shared ranking and counter policies

- Added bounded owner-local ranking snapshots, AFK decisions with midpoint-to-even rounding and UID-scoped warning confirmation, channel count/kick candidates, numeric alone return policy, rank thresholds and staged time/score/notification decisions. No transport sender or permission changes. Mixed bot groups are excluded from human channel counts; UID warning tracking replaces recyclable client IDs. Owners must authorize and revalidate all actions against the current epoch.
- Added shared online counter state with legacy UserIds/UserNames JSON, daily reset window and channel display, plus bounded statistics array append. Persistence must be committed by the owner; limits reject oversized state rather than discard records. Legacy OnlineCount moderation/geolocation not ported. No auto activation.
- Corrected R85 invalid C++ float literal (0f to 0.0f). Added deterministic native source checks and CMake registration, not executed.
- Inventory: 392 reference paths; 316 mapped/reconciled (80.61%), 76 unmapped. R86 maps 7 partial paths; cumulative R63-R86 101 source-complete standalone/reconciled and 78 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R87 — Legacy moderation, channel activity and WatchParty wire format

- Added bounded shared username matching, three-move/five-second monotonic history and admin notification candidate selection; refuse all-matching wildcard and unsupported non-ASCII insensitive rules. Historic AFK move/warning policy remains opt-in, no command executed. OnlineCount can reuse the same moderation policies, not integrated.
- Added channel visit and ignore JSON compatibility, saturating-reject count limits, paginated reports and UTF-16-safe marking proposals. Explicit observation-complete gate, protected parent, occupied-channel and repeated-mark safeguards are deliberate conservative deviations; no deletion, live rename, report send or bot move. Owner must prove scope and rights and revalidate current state.
- Added WatchParty POST request/response formatting with fixed HTTPS origin and safe room segment; actual network POST and command hookup remain pending. Added source-only tests and CMake registration.
- Inventory: 392 reference paths; 320 mapped/reconciled (81.63%), 72 unmapped. R87 maps 4 partial paths; cumulative R63-R87 101 source-complete standalone/reconciled and 82 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R88 — AutoChannel, legacy activity and JSON storage, chat wire

- Added complete-tree validation and scoped AutoChannel reconciliation with bounded naming, two empty channels per capacity, explicitly owned deletion candidates, occupied/non-leaf protection and no bulk destructive rebuild. Legacy Controls navigation now requires the sole occupant to be the bot itself; channel spec validates UTF-16 length. No permission grants, moves or server mutation.
- Added bounded monotonic channel/user activity accounting, ignoring long gaps and ambiguous duplicate identities, with ranked channel output. This deliberately does not credit time across changed channels or disconnected intervals.
- Implemented legacy KBDB JSON CRUD over existing directory-relative atomic persistence helpers. Missing IDs are reported rather than silently ignored; caller serializes access and handles uncertain durability. No new storage format or managed source deletion.
- Added bounded ChatGPT request/response wire adapter without embedding credentials or making network calls; model text cannot inject BBCode. Existing GET-only HTTP worker must be extended with approved fixed-origin POST. Source-only test target added.
- Inventory: 392 reference paths; 325 mapped/reconciled (82.91%), 67 unmapped. R88 maps 1 standalone implementation and 4 partial paths; cumulative R63-R88 102 source-complete standalone/reconciled and 86 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R89 — External status and welcome policies

- Added bounded BattleMetrics response and fixed-origin URL builders, asset display request/response formatting, voter JSON and vote-tier reconciliation. No credentials copied from managed source. Only explicitly verified Steam-to-UID mappings can drive reward proposals; removal requires admitted complete data, never an HTTP failure. No live request, group change or channel edit. CSV, vote summary, SQLite data migration, authorization and shared HTTP integration remain open.
- Added legacy newcomer message and poke generation using admitted client snapshots, bounded user lists and neutralized user-supplied BBCode. Duplicate welcome from membership in both historical newcomer groups is intentionally coalesced. Event and authorized send integration pending.
- Exposed legacy KBDB whole-list save using the existing checked atomic writer. Added deterministic source-only tests for new policies.
- Inventory: 392 reference paths; 328 mapped/reconciled (83.67%), 64 unmapped. R89 maps 3 partial paths; cumulative R63-R89 102 source-complete standalone/reconciled and 89 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R90 — Legacy media adapters and epoch-bound group requests

- Reused NativeYoutubeProvider for canonical link and first-result resolution, avoiding the managed hardcoded executable and independent subprocess. Direct-download selection and worker admission must be provided by the owner; no process executed. Added validated video metadata formatting, bounded ISO duration, daily counter and admitted MP3 catalog with literal search, paged list and caller-supplied unbiased index. No arbitrary path enumeration, implicit volume changes or live playback; command/events still pending.
- Added UID/DB-ID and epoch-bound group-list/mutation request preparation over NativeTsClientView and base requests. Explicit authorization and group allowlist are required; the hybrid response correlation needed by NativeFullClient remains unresolved. No IServerGroupManager implementation or actual sends claimed.
- Added deterministic source checks and CMake registration; no execution.
- Inventory: 392 reference paths; 332 mapped/reconciled (84.69%), 60 unmapped. R90 maps 4 partial paths; cumulative R63-R90 102 source-complete standalone/reconciled and 93 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R91 — Ranking orchestration, onboarding and legacy rank import

- Added UID-bound staged onboarding, six setup steps, two-letter language normalization, localized answer comparison (ASCII case folding, exact non-ASCII), explicit rule consent, completion/member/channel proposals and safe profile changes. Refusing rules no longer advances or grants membership; restart clears stale completion/consent. No group or channel mutation or private message send.
- Added staged credit transfer with finite positive amounts, no self transfer and exact float debit/credit equality; two-record atomic persistence with revision validation is still required. Administrator credit and legacy rank edits require explicit command authorization and the configured admin group. No unrestricted setstep or non-transactional credit transfer migrated as executable commands.
- Added bounded legacy rank export decoder with UID deduplication retaining greatest time, checked invariant duration parsing and a five-task owner-local cycle with generation/sequence tickets, non-overlap, delay and stop invalidation. Existing thresholds reused. Live scheduler, service composition, LiteDB migration and command registration remain pending.
- Added source-only deterministic checks and CMake registration. All Plugins reference paths now have a mapping; many are still partial, not native runtime parity.
- Inventory: 392 reference paths; 336 mapped/reconciled (85.71%), 56 unmapped. R91 maps 4 partial paths; cumulative R63-R91 102 source-complete standalone/reconciled and 97 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R92 — Managed utility, media and reference test migration

- Ported span lifetime, ring queue, three shuffle algorithms, seed roundtrips, all original text split budgets/fixture, seven color cases, three M3U fixtures and YouTube match/restore tests. Color output deliberately asserts balanced native tags; rejection status replaces managed exceptions. Added active snapshot history checks for a commented-out managed test and partial legacy YouTube compatibility checks. No external process, network or DB access in these new tests.
- Expanded native PCM stereo tests to 1/960/65536 samples with byte-exact independent expectations and canaries; existing gain suite covers signed sample space. Cross-language pinned ABI comparison remains pending. Reconciled existing crypto and identity known-answer fixtures and shared process-supervision TSV; existing rights-tree resolved fixtures are partial (TOML matcher/OR path pending).
- Inventory: 392 reference paths; 351 mapped/reconciled (89.54%), 41 unmapped. R92 maps 10 source test ports/reconciliations and 5 partial paths; cumulative R63-R92 112 source-complete standalone/reconciled and 102 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained. Test source coverage is not execution evidence.

### R93 — FFmpeg arguments, admission and existing media/transport test reconciliation

- Added exact legacy URL argv and HLS option/seek fixtures, all invalid argv cases, bounded session-limit cases and producer EOF/reconnect policy assertions. Reused the existing process-supervision gate suite (all five managed gate behaviors). No new process or transport implementation claimed.
- Reconciled specific existing native tests for ICY/HLS lifecycles, fan-out metrics, cancellation and cleanup, license block parsing, Opus direct-reference comparison, voice mix, token store and UDP endpoint filtering. These are partial where managed differential, pinned-runtime, adapter or end-to-end assertions remain; existing native tests were inspected, not run. CMake registers the new source test target.
- Inventory: 392 reference paths; 367 mapped/reconciled (93.62%), 25 unmapped. R93 maps 3 source test ports/reconciliations and 13 partial paths; cumulative R63-R93 115 source-complete standalone/reconciled and 115 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained. Test source coverage is not execution evidence.

### R94 — Voice admission, verified image and offline token fixtures

- Ported all five managed voice admission fixtures, using the existing native protection enum and generation/id sequence. Ported verified-image fixtures with real scratch-file admission/replacement, digest, path, mode, symlink, empty/oversize and FIFO checks; no executable image is loaded. Added offline token serializer assertions for sorted rows, original Unicode/sentinel bytes, duplicates and malformed/over-limit sources. Actual LiteDB extraction remains pending.
- Expanded native QuickLZ corpus from 36 to 68 length/mode combinations matching managed synthetic inputs. Native roundtrip does not replace independent cross-language byte parity. Reconciled existing command-filter, decoder pool and crypto/receive boundary source assertions as partial only.
- Registered new tests under existing Linux/crypto source target guard; no process, filesystem fixture, test or build executed during migration.
- Inventory: 392 reference paths; 374 mapped/reconciled (95.41%), 18 unmapped. R94 maps 2 source test ports and 5 partial paths; cumulative R63-R94 117 source-complete standalone/reconciled and 120 partial, earlier 137 mixed. No build, test, runner dispatch, merge or release; C# sources retained. Test source coverage is not execution evidence.

### R95 — Native runtime, storage, media, message and conformance fixtures

- Added actual source fixtures for native runtime/validation identity, read-only native document probe, durable replacement failure and linked plugin publication/revocation, header-only web policy, typed message decoding and deterministic YouTube selection. Native replacement boundaries are not CLR/LiteDB/Kestrel compatibility claims.
- Expanded native voice mix tests to exercise the receive owner and captured connection binding (including replay, expiry and retirement). Extended PCM merge ABI tests to exercise the actual passive merge pipe using all six managed scenario shapes with independent scalar expectations and canaries; native span-offset behavior is intentional. Reconciled existing audio timing and PCM mixdown conformance drivers without execution.
- Inventory: 392 reference paths; 386 mapped/reconciled (98.47%), 6 unmapped. R95 maps 4 source test ports/reconciliations and 8 partial paths; cumulative R63-R95 121 source-complete standalone/reconciled and 128 partial, earlier 137 mixed. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R96 — Last unmapped reference paths: image, Opus boundary and playback lifecycle

- Added opt-in MagickWand raster, size and animated GIF fixtures; explicit isolated raster-only policy admission is required. Added native graph/ABI Opus benchmark preserving all six fragmentation workloads and balanced samples, without claiming managed allocation or cross-language equivalence.
- Added real native play-manager ticket, graph ownership, stale callback and source-slot lifecycle tests; managed asynchronous shims are retained as references. Corrected graph disposal to report paused. This is not a full native async transport qualification.
- Inventory: 392 reference paths; 392 mapped/reconciled (100.00%), 0 unmapped. R96 maps 6 partial paths; cumulative R63-R96 121 source-complete standalone/reconciled and 134 partial, earlier 137 mixed. Initial mapping is complete only; partial completion, older audit, runtime integration and later qualification remain required. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R97 — Durable native history and atomic ranking credits

- NativeDbStore now supports bounded revision-checked atomic multi-row commits. NativeUserRepository uses this for existing-user updates; credit module registers the four legacy credit commands with authenticated actor checks, explicit admin group checks, positive finite amounts, unique exact recipient and one durable debit/credit publication. No confirmation is issued before commit; uncertain persistence must be reconciled, not retried. The module still needs the live trusted-session owner and reply adapter.
- NativeHistoryStore adds per-bot native durable log/rename/delete, reload and persisted allocation high-watermark/deleted-ID FIFO using the existing typed history state. Scratch-file fixtures cover reopen, failed writes, ordering, metadata preservation, stale revision, duplicate batch, malformed commands, unauthorized caller and atomic balances. Native store size/node caps and legacy LiteDB conversion remain limitations; no runtime activation or test execution.
- Inventory: 392 mapped (100%), 0 unmapped; 122 source-complete standalone/reconciled, 133 partial, 137 older mixed. HistoryTests is promoted for source fixture coverage only. HistoryManager remains in older mixed cohort until full audit. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R98 — Authenticated voice receive through the existing transport owner

- Added strict EAX-only callback carrying the verified outer packet ID/generation and full borrowed payload. The existing diagnostic parsed observer remains compatible; strict mode consumes authenticated replay state even when local consent/rate/format policy drops the packet, and admits separate encrypted whisper lane. Legacy cleartext is never forwarded to this strict owner.
- OwnedConnection and OwnedReconnect now explicitly attach one shared authenticated observer only after confirmation, derive the endpoint from the actual connected UDP socket, forward through the existing shared poll path, and revoke the observer on close/retirement/failure. NativeVoiceTransportObserver binds the existing mix owner; sender visibility/consent remains explicit and must be wired by the trusted application owner. No default activation, second socket, recording or thread. Late attachment may require a new session because the receive generation window is deliberately bounded.
- Added source fixture for actual session-key EAX normal voice/whisper, outer-vs-inner sequence, tamper, replay after policy change, scratch wipe, strict no-cleartext fallback. No execution. Inventory remains 392 mapped, 0 unmapped; 122 source-complete standalone/reconciled, 133 partial, 137 older mixed. No build, test, runner dispatch, merge or release; C# sources retained.

### R99 — Native expression commands and typed dispatch

- Implemented actual MainCommands take/if/rng/eval/param/xecute handlers, registered in native_main_commands.h. Bounded take with Unicode whitespace and checked indexes; invariant decimal subset and lazy conditional branches; owner-local noncryptographic RNG; eval forwards lazy arguments without text interpolation, shares rights and complexity, limits reentry; alias parameters restore context even on error. Exact legacy culture/CLR conversion and general wrapped command objects remain pending. Explicit rejection of extra arguments where bounded handlers require fixed arity.
- Added typed integer overload factory with checked ranges and lazy error propagation, plus deterministic dispatcher source fixtures covering managed take/if cases, tails, overload priority, aliases, rights and recursion. No tests run. Runtime registry still requires service-owner composition.
- Inventory remains 392 mapped, 0 unmapped; 122 source-complete standalone/reconciled, 133 partial, 137 older mixed. Three partial paths advanced, none promoted. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R100 — End-to-end native rights policy and command admission

- Reused the existing owned TOML policy/parser/compiler instead of adding a second parser. Corrected wildcard expansion to include the exact base command and dot-separated descendants, while still rejecting ambiguous neighboring names. Added a complete-evidence evaluation path so missing group/permission/other matcher observations cannot silently skip a deny branch.
- Added NativeRightsCommandGate for authenticated TS commands and the existing NativeWebApi rights callback. It evaluates an immutable policy snapshot, requires explicit provenance, uses typed actual peer addresses without DNS, and never enables implicit localhost/admin bypass. Failed policy reload disables subsequent dispatch; API token-dependent policies fail closed at this adapter because plaintext tokens are not retained. Runtime activation, actual permission snapshot acquisition and connection event wiring remain pending.
- Added both original NativeRightsTreeReferenceTests TOML fixtures through the real compiler/matcher, plus wildcard, malformed policy, IP, evidence and actual dispatcher source cases. No execution. Inventory remains 392 mapped, 0 unmapped; 123 source-complete standalone/reconciled, 132 partial, 137 older mixed. One unit fixture promoted for source coverage; other rows advanced without claiming runtime completion. No build, test, runner dispatch, merge or release; C# sources retained.

### R101 — Durable named playlists, history commands and structured API values

- Added serialized directory-owned NativePlaylistStore using the existing legacy playlist codec and atomic file replacement, refusing unsafe identifiers, unknown records and uncertain persistence. Concrete library commands now perform durable named-list mutations, history queries/edits, enqueue/play and checked jump/next/previous on the real NativePlayManager ticket state. Chat deletion requiring confirmation remains unavailable; API deletion requires its existing command right. NativeStructuredResult preserves raw JSON independently of text formatting; authenticated adapters supply invoker metadata without trusting command arguments.
- Added source fixture for real directory persistence/reopen, competing owner, staging failure, unsafe paths, playlist edits, native ticket requests, history and structured authenticated API admission. Deliberate restrictions: named-list IDs ASCII safe subset, substring rather than glob, merge refuses truncation, .mix mutation limited to clear, exact result fields and link restoration pending. No live daemon activation. Inventory remains 392 mapped, 0 unmapped; 123 source-complete standalone/reconciled, 132 partial, 137 older mixed. No promotion without full coverage. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R102 — Compose native graph/manager lifecycle and history publication

- NativePlaybackCoordinator pairs manager and graph tickets and consumes only current worker completions. Replaced retry-ticket reuse with a fresh ticket per attempt, pending graph cancellation no longer stops an existing source, EOF retires logical and graph state, and stop retires both through one registered handler. History is committed once after successful graph publication; a failed/uncertain history write is reported separately and never retried automatically. Temporary resources still need an explicit cleanup owner and are refused by this coordinator.
- Reconciled history id (object, last/next descriptors), history last without amount (play most recent), managed history UTC Timestamp/UserInvokeId fields, and PlaylistInfo/PlaylistItemGetData JSON shapes. Optional link restoration must be metadata-only; no external calls from the command owner. Corrected R101 command count to 23.
- Added source fixture for actual paired graph/manager tickets, late completion, deferred EOF, history write failure, once-only logging and stop rights. No live daemon wiring or worker execution. Inventory remains 392 mapped, 0 unmapped; 123 source-complete standalone/reconciled, 132 partial, 137 older mixed. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R103 — Shared native resolver worker and asynchronous media commands

- Added NativeResolverJobs using existing fixed SharedWorkerPool and LinuxWorkerWake, per-job stop source, deadline, unique service token and explicit bot lifetime routing. Worker-mode resolver preserves cancelled temporary results until the trusted retirement callback takes custody. Metadata-only list operations may retain canonical metadata after retirement; temporary playback is still rejected, cleanup failure is surfaced and blocks new admission after collection. No provider or process execution in this turn.
- NativeMediaCommandOwner registers seven concrete resolver-backed command submissions, revalidates rights on completion, rejects stale play tickets and store revisions, applies named-list imports in a single durable write, and dispatches actual queued by-id resolution. Successful link play reuses resolved resource rather than performing a second provider call. Command success is explicitly only job admission; final response delivery, no-argument play, actual provider/process owner and runtime activation remain pending. Only one outstanding operation per bot owner; bounded shared pool is not per-bot.
- Source fixture covers actual worker handoff, cancellation, scratch custody, stale edits/tickets, rights revocation and typed queue resolution. Inventory remains 392 mapped, 0 unmapped; 123 source-complete standalone/reconciled, 132 partial, 137 older mixed. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R104 — Shared service poll and isolated resolver completion routing

- NativeMediaService owns bounded unique bot lifetime routes and routes worker completions only to their current owner. Retired routes cannot mutate replacement bots; cleanup failures are surfaced even for retired requests. Round-robin pumping limits per-iteration resolution admission. The existing NativeServicePoll can now wait for resolver eventfd alongside UDP, media, control, other worker and local HTTP descriptors, without a second poll loop.
- Reauthorization now preserves TS/API invocation origin. Reports carry original principal and right, not proof of a current transport session; actual replies require session validation. Stop/replacement invalidates stale in-flight playback work on next owner synchronization; no-argument play resumes through the admitted owner callback or selects current queue. Added source fixture for three routed jobs, retired route isolation, actual eventfd through common poll adapter and cross-bot durable list separation.
- Still not activated by the live daemon; no decoder worker, FFmpeg launch or actual reply transport in this stage. Inventory remains 392 mapped, 0 unmapped; 123 source-complete standalone/reconciled, 132 partial, 137 older mixed. No build, test execution, runner dispatch, merge or release; C# sources retained.

### R105 - Start the daemon decoder on the existing shared worker pool

- The trusted autoplay entry point submits owned FFmpeg argv on the same bounded queue as connection work. The detached decoder leaves UDP available to the poll thread. Results carry the registered connection handle, epoch and attempt. The owner checks the deadline and current channel proof before attaching the existing PCM/Opus reactor and TeamSpeak voice sink.
- Retirement cancels a queued launch, retains the registration through collection, and reuses its worker slot for decoder cleanup. Shutdown joins the workers before discarding unprocessed completions. Daemon sessions discard stderr to avoid a per-decoder capture thread and a join during EOF polling. The existing diagnostic API still captures duration for callers that request it.
- Added source fixtures for slot admission, UDP availability, retirement, cleanup and noisy stderr with exact stdout, exit result and quota release. Inventory remains 392 mapped, 0 unmapped; 123 source-complete standalone/reconciled, 132 partial, 137 older mixed. No build, test execution, FFmpeg launch, runner dispatch, merge or release. Resolver-driven playback, admitted media inputs and scratch custody, transport-bound command replies and production qualification remain open.

### R106 - Launch resolved local candidates through the existing transport owner

- Added the transport start adapter for `NativeMediaCommandOwner` candidates in `NativePlayManager`. It pairs the current manager ticket with the reactor attachment generation and requires the application's session revalidation at admission and publication. Rejected or superseded launches retire without applying the completion to another ticket.
- Caller supplies an already admitted, read-only CLOEXEC regular file for WAV, MP3, FLAC or Ogg. The worker duplicates it onto FFmpeg stdin, forces the demuxer and restricts I/O to pipes. No pathname is reopened; nonzero offsets and temporary/ICY resources are excluded. The daemon decoder worker can now retire a track and discard staged voice without closing a healthy socket. Transport retirement still keeps the registration alive through cleanup.
- Added source fixtures for resolver ticket and session changes, live-slot cleanup, and reading descriptor bytes after the pathname has been removed. The daemon has no authenticated command route or descriptor-admission provider configured for this adapter yet. Scratch custody, URL/redirect policy, seek, EOF/playlist continuation and final replies remain open. Inventory remains 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 older mixed. No build, test execution, FFmpeg launch, runner dispatch, merge or release.

### R107 - Opt-in authenticated local playback in the daemon

- Pass a pre-opened directory as `--media-dir-fd FD` and use `commands CONTROLLER_UID` for the source field of a modern profile. The profile keeps its pinned server and confirmed channel. It accepts a direct private `!play <relative file>` or `!stop` from the configured UID and requires a correlated `clientinfo` response for that client in the bot's channel. Pending intent and launch authorization are tied to the bot connection handle, epoch and attempt and are invalidated on observed sender movement, departure or client-ID reuse.
- The existing decoder worker resolves WAV, MP3, FLAC and Ogg relative to the inherited directory with Linux `openat2`. Traversal, symlinks, mount crossings, multiply linked files and non-regular objects fail admission. FFmpeg reads only the resulting descriptor; no new worker or socket is created for media. One local track at a time; stop and EOF free the decoder while keeping the channel connection. The existing tracked-response timeout still retires a desynchronized transport.
- Added source fixtures for private-target parsing, correlated admission and sender departure, directory confinement and descriptor lifetime. This profile does not enable the general rights dispatcher, remote URLs, temporary files, replacement or playlist continuation, or private status replies. No build, test, FFmpeg, workflow or deployment was run. Inventory remains 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.

### R108 - Return local playback outcomes over the authenticated TeamSpeak connection

- The opt-in daemon responds to local `!play` and `!stop` with private status text. Success requires a voice packet accepted by the existing playback sink. Decoder startup errors, invalid filenames, busy playback, cancellation and stop have fixed text with no paths, UIDs or private diagnostic details.
- Each pending reply has a short deadline and a fresh, correlated `clientinfo` check for the original client ID, configured UID and bot channel. Bot handle/epoch/attempt changes or observed sender departures, moves or ID reuse discard stale replies before send. There are two reply slots per bot. `sendtextmessage` is staged once through the existing tracked command lane. Revalidation and send are separate protocol operations, and there is no end-to-end delivery claim.
- Source fixtures cover withheld success before the first packet, private send fields, wrong-UID suppression, sender departure before send, and reporting a decoder failure. The general dispatcher, remote playback, temporary files and playlist continuation remain open. No build, test execution, FFmpeg run, workflow dispatch or deployment. Inventory stays at 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.

### R109 - Advance the authenticated local queue at end of track

- The opt-in daemon accepts private `!add <relative file>` from the configured controller. Entries are appended to the existing native playlist in order; an idle bot starts the first item. The playlist's existing capacity bounds an uninterrupted run, and its temporary queue is cleared after drain or `!stop`. `!play` on an active queue still reports busy.
- The current attachment generation must match the manager's EOF transition. Track retirement waits for the last staged audio to drain, and next-track launch waits for decoder cleanup on the shared worker. The original submitter's live `clientinfo` is rechecked before a deferred start. Revoked or expired grants and failed tracks are skipped in order. `!stop` retires the track and drops queued grants without closing a healthy connection.
- Added source fixtures for append order, blocking next-track launch during cleanup, fresh grant checks, removing a departed controller's entry, and clearing the queue on stop. Named playlist playback, seek, remote and temporary media and general command routing remain open. No build, test execution, FFmpeg run, workflow dispatch or deployment. Inventory remains 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.

### R110 - Load named local playlists into the daemon queue

- The opt-in daemon accepts `--playlist-dir-fd FD` alongside `--media-dir-fd FD`. `!list queue NAME` appends the stored tracks in order. `!list play NAME [INDEX]` replaces the queue after successful admission, starting at an optional zero-based index. Playlist IDs use the existing store rules. These commands read the existing playlist files without editing them.
- One existing resolver worker pool instance, configured with one worker for all command profiles, reads the authoritative `NativePlaylistStore` and wakes the common poll loop. It accepts only local relative WAV, MP3, FLAC and Ogg records, rejecting the entire list if a record requires another provider. Media file authorization remains with the decoder worker. The original controller is rechecked after loading and each deferred track still requires its own live grant. `!stop`, session invalidation and expiry discard late results.
- Added source fixtures for async loading, traversal rejection, append order, indexed replacement after cleanup, rejecting mixed lists without replacing playback, stale controller proof and late completion after stop. Remote playback, mutable named-list commands, seek and broader rights integration remain open. No build, test execution, FFmpeg use, workflow dispatch or deployment. Inventory stays at 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.

### R111 - Edit named local playlists with an explicit launcher grant

- `--playlist-write-dir-fd FD` opts the command daemon into writes. The existing read-only flag still loads lists without accepting mutations. The configured and reverified channel controller can use `!list create NAME [TITLE]`, `!list add NAME FILE`, `!list name NAME TITLE` and `!list item move NAME FROM TO` with zero-based positions. These commands edit durable storage; current playback uses its earlier queue snapshot.
- Reads and writes share one bounded service worker and the existing poll wake descriptor. Writes use the existing exclusive store lock, checked staging file, atomic publish and directory sync. Cancellation that wins the publication claim preserves the previous file; once the worker claims publication, it returns the real storage result. A failed final directory sync is reported as uncertain and disables further access through that store. Private results require a fresh session check.
- Source fixtures cover opt-in edits, duplicate creation, relative-file validation, order and title persistence, read-only admission, denied publication and cancellation after publication. Deleting lists, remote media, seek and broader rights integration remain open. No build, test execution, FFmpeg run, workflow dispatch or deployment. Inventory remains 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.

### R112 - Complete additional authenticated named-playlist item edits

- Under the existing explicit write-directory grant and correlated private controller admission, `!list item name NAME INDEX TITLE`, `!list item delete NAME INDEX` and `!list clear NAME` reuse the single serialized storage worker and existing cancellation/publication boundary. Indices are zero-based, item titles use the existing bounded UTF-16 title policy, and extra arguments and invalid indices fail closed. Clearing preserves the named playlist and its title; current playback remains an independent snapshot. Whole-list deletion requiring separate confirmation, merge, `.mix` edits and remote-media admission remain outside this increment.
- Added source fixtures for item title and order persistence, item deletion, invalid/out-of-range input, empty-list persistence with unchanged title, and the read-only worker gate. No build, test execution, FFmpeg launch, runner dispatch or deployment. Inventory remains 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit; no promotion without complete coverage.

### R113 - Merge named local playlists on the existing worker

- `!list merge DESTINATION SOURCE` uses the existing authenticated private controller and explicit write-directory grant. Both lists must contain only admitted relative local WAV, MP3, FLAC or Ogg records; no media is opened or decoded by this storage operation. The existing NativePlaylistStore merge now accepts a publication claim and optional admission predicate, preserving the existing generic API. It copies complete items in source order without truncation, preserves the destination title, and never modifies a distinct source list. An explicit self-merge uses the pre-edit snapshot and still obeys capacity. The current playback queue is unchanged.
- Added source fixtures for source-order/title preservation, unsafe source and destination, malformed or missing source, rejected publication preserving revision, read-only gating and refusal of capacity overflow. No build, test execution, FFmpeg launch, runner dispatch or deployment. Whole-list deletion confirmation, .mix edits, remote playback and broader rights integration remain open. Inventory remains 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.

### R114 - Confirm permanent named-playlist deletion

- The existing authenticated controller and explicit write-directory grant admit `!list delete NAME`. A serialized read checks the named playlist and captures the store revision. A bounded private prompt gives the exact `!list delete NAME confirm TOKEN` command, with the unique worker token. The challenge is armed only when the prompt is staged on the tracked send lane (not proof of delivery), expires after 30 seconds, and is consumed at most once. A separate fresh controller/channel proof, identical connection/session and name, and unchanged global store revision are required. Observed departure or reconnect invalidates the pending challenge. Any intervening committed store mutation conservatively requires a new confirmation. The new explicit token syntax is narrower than the managed generic yes/no conversation.
- The worker reuses the existing exclusive store lock, cancellation/publication boundary and directory sync; it checks safe file identity across its final read and never deletes media files or changes the current playback snapshot. Directory custody assumes no non-cooperating same-UID writer. A failed final sync is uncertain and disables further access; no automatic retry. Source fixtures exercise missing/mismatched/replayed challenges, sender invalidation, revision mismatch, successful deletion, read-only gate and denied publication. No build, test execution, FFmpeg launch, runner dispatch or deployment. Inventory stays 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.

### R115 - Toggle pause and resume in the authenticated local daemon

- Private `!pause` follows the managed toggle; `!resume` and argument-free `!play` resume a confirmed attachment idempotently. The observer captures the reactor generation before asynchronous controller/channel proof; a different or missing attachment, terminal state or unconfirmed startup is rejected. This narrower profile does not restart an idle queue with argument-free play. Existing shared reactor pause/resume suspends decoder ingress, retains queued and held packets and resumes without replacing the decoder or connection. A transport-staged datagram may still drain, and FFmpeg can remain resident behind pipe backpressure. No extra per-bot thread, worker, socket or timer. The existing transport/session timeout and guard policy still applies; no claim of immediate remote silence.
- Added source fixtures for idle and wrong-channel rejection, changed attachment before proof, pausing blocked playback, appending during pause, argument-free resume, idempotent resume, toggle, stop while paused and no extra launch. Existing reactor source fixtures already cover held-packet retention and paced resume. Updated daemon help for R112-R115 commands. No build, test execution, FFmpeg launch, runner dispatch or deployment. Inventory stays 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.
- Static follow-up: aligned the test double's startup enum with GuardedPlaybackOwner::Start, including the decoder_failed value referenced by the existing local adapter template. This is a source-level fixture correction, not a successful compilation result.

### R116 - Authenticated next and previous on the native queue

- Private `!next` and `!previous` capture the confirmed reactor attachment generation before the existing controller/channel proof, reject stale or unconfirmed tracks and preserve playback at queue boundaries. This local profile deliberately does not wrap at the ends. Per-index session grants replace the consumed FIFO: bounded by the existing 1000-item playlist, retained only for the current queue, invalidated on observed client changes, and freshly rechecked before any selected file starts. Previous is not an implicit authorization to replay a revoked item. Normal EOF, failure and cancellation use the same cursor; failed selections continue forward under the existing policy.
- The current attachment is retired through the existing transport owner, which discards staged old voice and queues decoder cleanup. A fresh manager ticket selects the adjacent index, and no new decoder starts before shared cleanup and proof complete. Switching from paused playback starts the new track normally. No extra worker, socket or per-bot thread. Success is reported only through the existing playback-start reply after sink acceptance, not proof of remote playback. Added source fixtures for boundary rejection, wrong channel, stale attachment, blocked cleanup, previous replay, EOF after backwards navigation, revoked grants and stop. No build, test execution, FFmpeg launch, runner dispatch or deployment. Inventory stays 392 mapped, 0 unmapped, 123 source-complete standalone/reconciled, 132 partial and 137 to audit.
