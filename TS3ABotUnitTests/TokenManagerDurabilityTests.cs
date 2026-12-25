// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot;
using TS3AudioBot.Config;
using TS3AudioBot.Sessions;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class TokenManagerDurabilityTests
	{
		private string directory;
		private ConfDb config;

		[SetUp]
		public void CreateScratchPath()
		{
			var expectedRuntime = Environment.GetEnvironmentVariable("MSSV_TEST_TOKEN_RUNTIME");
			if (expectedRuntime != null)
				Assert.AreEqual(expectedRuntime, Environment.Version.ToString(), "exact compatibility runtime");
			var expectedOffset = Environment.GetEnvironmentVariable("MSSV_TEST_TOKEN_UTC_OFFSET");
			if (expectedOffset != null)
			{
				Assert.AreEqual(TimeSpan.FromHours(int.Parse(expectedOffset, System.Globalization.CultureInfo.InvariantCulture)),
					TimeZoneInfo.Local.GetUtcOffset(DateTime.UtcNow), "Test process must actually use the selected timezone");
				TestContext.WriteLine("MSSV_TOKEN_LOCAL_UTC_OFFSET=" + TimeZoneInfo.Local.GetUtcOffset(DateTime.UtcNow));
			}
			directory = Path.Combine(Path.GetTempPath(), "audiobot-token-contract-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			config = new ConfDb();
			config.Path.Value = Path.Combine(directory, "fixture.db");
		}

		[TearDown]
		public void RemoveScratchPath() => Directory.Delete(directory, true);

		private const string User = "synthetic-token-fixture";
		private static string Value(string credential) => credential.Substring(User.Length + 1);

		[Test]
		public void RotationReplacesCachedAndPersistedToken()
		{
			string current;
			using (var db = new DbStore(config))
			{
				var manager = new TokenManager(db);
				string previous = Value(manager.GenerateToken(User));
				current = Value(manager.GenerateToken(User));
				Assert.IsTrue(previous != current);
				Assert.IsTrue(manager.GetToken(User)?.Value == current);
			}
			using var reopened = new DbStore(config);
			Assert.IsTrue(new TokenManager(reopened).GetToken(User)?.Value == current);
		}

		[Test]
		public void ExpiredTokenDoesNotReturnAfterReopen()
		{
			using (var db = new DbStore(config))
			{
				var manager = new TokenManager(db);
				manager.GenerateToken(User, TimeSpan.FromMinutes(-1));
				Assert.IsNull(manager.GetToken(User));
			}
			using var reopened = new DbStore(config);
			Assert.IsNull(new TokenManager(reopened).GetToken(User));
		}

		[Test]
		public void ColdLookupRejectsExpiredTokenBeforeAnyCacheLookup()
		{
			using (var db = new DbStore(config))
				new TokenManager(db).GenerateToken(User, TimeSpan.FromMinutes(-1));
			using var reopened = new DbStore(config);
			var manager = new TokenManager(reopened);
			Assert.IsNull(manager.GetToken(User));
			Assert.IsNull(manager.GetToken(User));
		}

		[Test]
		public void ColdLookupRetainsFutureUtcExpiryWithoutTimezoneShift()
		{
			DateTime expected;
			using (var db = new DbStore(config))
			{
				var manager = new TokenManager(db);
				manager.GenerateToken(User, TimeSpan.FromMinutes(10));
				expected = manager.GetToken(User).Timeout;
			}
			using var reopened = new DbStore(config);
			var token = new TokenManager(reopened).GetToken(User);
			Assert.IsNotNull(token);
			Assert.AreEqual(DateTimeKind.Utc, token.Timeout.Kind);
			Assert.LessOrEqual(Math.Abs((token.Timeout - expected).TotalMilliseconds), 1.0,
				"BSON millisecond precision permits truncation, not a timezone offset");
		}

		[Test]
		public void FailedDurableRotationCannotPublishUncommittedToken()
		{
			string previous;
			TokenManager manager;
			using (var db = new DbStore(config))
			{
				manager = new TokenManager(db);
				previous = Value(manager.GenerateToken(User));
			}
			Assert.Catch(() => manager.GenerateToken(User));
			Assert.IsTrue(manager.GetToken(User)?.Value == previous, "failed persistence must not change accepted cache value");
			using var reopened = new DbStore(config);
			Assert.IsTrue(new TokenManager(reopened).GetToken(User)?.Value == previous);
		}

		[Test]
		[Timeout(10000)]
		public async Task TwoOverlappingRotationsLeaveOneConsistentDurableValue()
		{
			string current;
			using (var db = new DbStore(config))
			{
				var manager = new TokenManager(db);
				using var ready = new CountdownEvent(2);
				using var release = new ManualResetEventSlim();
				using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
				Func<string> rotate = () =>
				{
					ready.Signal();
					release.Wait(timeout.Token);
					return Value(manager.GenerateToken(User));
				};
				var a = Task.Run(rotate);
				var b = Task.Run(rotate);
				try { Assert.IsTrue(ready.Wait(TimeSpan.FromSeconds(3))); }
				finally { release.Set(); }
				var values = await Task.WhenAll(a, b).WaitAsync(timeout.Token);
				current = manager.GetToken(User)?.Value;
				Assert.IsNotNull(current);
				Assert.IsTrue(values[0] != values[1]);
				Assert.IsTrue(current == values[0] || current == values[1]);
			}
			using var reopened = new DbStore(config);
			Assert.IsTrue(new TokenManager(reopened).GetToken(User)?.Value == current);
		}
	}
}
