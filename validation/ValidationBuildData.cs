// Source-only validation identity. Never included by the normal release build.
[assembly: System.Reflection.AssemblyVersion("0.0.0.0")]
[assembly: System.Reflection.AssemblyFileVersion("0.0.0.0")]
[assembly: System.Reflection.AssemblyInformationalVersion("0.0.0-validation")]

namespace TS3AudioBot.Environment
{
    public partial class BuildData
    {
        partial void GetDataInternal()
        {
            Version = "0.0.0-validation";
            Branch = "validation";
            CommitSha = "validation";
            BuildConfiguration = "validation";
        }
    }
}
