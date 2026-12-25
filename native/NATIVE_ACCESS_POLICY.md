# Native compile-time access

`TS3AudioBot/Properties.cs` and `TS3AudioBot/Properties/InternalsVisibleTo.cs` contain the same managed assembly attribute granting TS3ABotUnitTests internal access. They do not define runtime code. C++20 has no managed assembly visibility attribute: native tests use public header interfaces and existing explicit friend declarations where needed. Do not make private members public merely to reproduce the managed assembly attribute. Both references remain unchanged. No build or test was run.

`TSLib/Properties.cs` additionally grants the trusted managed TS3AudioBot assembly access to internals. Native protocol/transport ownership remains enforced by the existing narrow C++ interfaces and friend declarations; no new public receive plugin interface is introduced. This is a metadata reconciliation, not a runtime implementation.
