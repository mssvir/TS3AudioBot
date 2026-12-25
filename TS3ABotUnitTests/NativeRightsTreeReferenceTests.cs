// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.IO;
using System.Threading.Tasks;
using TS3AudioBot.CommandSystem;
using TS3AudioBot.Config;
using TS3AudioBot.Dependency;
using TS3AudioBot.Rights;
using TS3AudioBot.Web.Api;
using TSLib;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class NativeRightsTreeReferenceTests
	{
		private string directory;
		private string path;
		private static readonly string[] Registered = { "cmd.bot.list", "cmd.help", "cmd.bot.info", "cmd.play", "cmd.stop", "cmd.extra" };
		private const string TestUid = "AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
		private const string OtherUid = "BBBBBBBBBBBBBBBBBBBBBBBBBBB=";

		[SetUp]
		public void Start()
		{
			directory = Path.Combine(Path.GetTempPath(), "rights-tree-reference-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			path = Path.Combine(directory, "rights.toml");
		}

		[TearDown]
		public void Stop() => Directory.Delete(directory, true);

		private RightsManager Load(string text)
		{
			File.WriteAllText(path, text);
			var conf = new ConfRights();
			conf.Path.Value = path;
			var manager = new RightsManager(conf);
			manager.SetRightsList(Registered);
			Assert.IsTrue(manager.Reload(), "synthetic policy must parse");
			return manager;
		}

		private static async Task AssertRights(RightsManager manager, string uid, params string[] expected)
		{
			var execution = new ExecutionInformation();
			execution.AddModule(new ApiCall(Uid.To(uid)));
			var actual = await manager.GetRightsSubset(execution, Registered);
			CollectionAssert.AreEquivalent(expected, actual);
		}

		[Test]
		public async Task NestedDenyAndSiblingUnionMatchNativeResolvedFixture()
		{
			var manager = Load(@"
""+"" = [""cmd.bot.list"", ""cmd.help""]
[ ""$read"" ]
""+"" = [""cmd.bot.list""]
[[rule]]
useruid = [""AAAAAAAAAAAAAAAAAAAAAAAAAAA=""]
""+"" = [""cmd.bot.info""]
""-"" = [""cmd.bot.list""]
[[rule.rule]]
isapi = true
""+"" = [""cmd.play""]
""-"" = [""cmd.bot.info""]
[[rule]]
useruid = [""AAAAAAAAAAAAAAAAAAAAAAAAAAA=""]
include = [""$read""]
""+"" = [""cmd.stop"", ""cmd.help""]
""-"" = [""cmd.help""]
");
			await AssertRights(manager, TestUid, "cmd.bot.list", "cmd.help", "cmd.play", "cmd.stop");
			await AssertRights(manager, OtherUid, "cmd.bot.list", "cmd.help");
		}

		[Test]
		public async Task NonmatchingAncestorBlocksMatchingGrandchildAndOrIsNotAnd()
		{
			var manager = Load(@"
""+"" = [""cmd.bot.list"", ""cmd.help""]
[[rule]]
useruid = [""AAAAAAAAAAAAAAAAAAAAAAAAAAA=""]
isapi = false
""+"" = [""cmd.bot.info""]
""-"" = [""cmd.bot.list""]
[[rule.rule]]
isapi = true
""+"" = [""cmd.play""]
""-"" = [""cmd.bot.info""]
");
			await AssertRights(manager, TestUid, "cmd.help", "cmd.play");
			await AssertRights(manager, OtherUid, "cmd.bot.list", "cmd.help");
		}
	}
}
