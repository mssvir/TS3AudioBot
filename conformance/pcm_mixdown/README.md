# PCM mixdown differential boundary

Run the exact checked-in managed ClientMixdown, PassiveMergePipe and audio
interfaces against the native PcmManagedMixdown with the same deterministic
aligned stereo LE16 operations. The C# standalone harness links the original
source files and uses minimal sender metadata shims (only ClientId equality
and Meta.In.Sender are exercised). It does not replace the real managed
application, does not validate metadata, concurrency or real network audio.

The common domain deliberately excludes nonzero read offsets (known managed
multi-producer offset issue), malformed data, sender departure, and more than
eight senders. Write returns void on the managed path, so compare observable
read lengths and **every output byte**, including untouched canaries. Native
accepted-prefix counts and invalid/offset/departure behavior have separate
native fixtures. No runtime fallback or production activation.

Each row in cases.tsv is W sender frames left right, or R requested bytes.
Values are decimal. Both harnesses read the same corpus and output one line
per read containing the actual count and all returned PCM bytes as hex.
Build the C++ driver with g++ -std=c++20 -I native/include; build the managed
project using the isolated .NET 10 SDK, C# 8 as in TSLib (no package dependencies), run both
with cases.tsv and compare stdout byte-for-byte.
