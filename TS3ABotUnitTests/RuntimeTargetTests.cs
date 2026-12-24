// Licensed under the Open Software License v. 3.0.
#if NET10_0
using NUnit.Framework;
using System;
using System.Reflection;
using System.Runtime.Versioning;
using TS3AudioBot.Web;
using TSLib.Full;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class RuntimeTargetTests
	{
		[Test]
		public void ApplicationLibraryAndFixtureActuallyTargetNet10()
		{
			Assert.AreEqual(10, Environment.Version.Major);
			foreach (var assembly in new[] {
				typeof(WebServer).Assembly,
				typeof(TsFullClient).Assembly,
				typeof(RuntimeTargetTests).Assembly })
				Assert.AreEqual(".NETCoreApp,Version=v10.0",
					assembly.GetCustomAttribute<TargetFrameworkAttribute>().FrameworkName);
		}
	}
}
#endif
