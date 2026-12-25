// Licensed under the Open Software License v. 3.0.
using LiteDB;
using NUnit.Framework;
using System;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using TS3AudioBot;
using TS3AudioBot.Config;
using TS3AudioBot.Sessions;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class NativeTokenSnapshotExporterTests
	{
		private string directory;
		private string path;

		[SetUp]
		public void Start()
		{
			directory = Path.Combine(Path.GetTempPath(), "native-token-export-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			path = Path.Combine(directory, "fixture.db");
			var offset = Environment.GetEnvironmentVariable("MSSV_TEST_TOKEN_UTC_OFFSET");
			if (offset != null)
				Assert.AreEqual(TimeSpan.FromHours(int.Parse(offset, CultureInfo.InvariantCulture)),
					TimeZoneInfo.Local.GetUtcOffset(DateTime.UtcNow));
		}

		[TearDown]
		public void Stop() => Directory.Delete(directory, true);

		private static BsonDocument Row(string uid, string token, DateTime expiry) => new BsonDocument
		{
			["_id"] = uid,
			["Token"] = token,
			["ValidUntil"] = expiry
		};

		private void Write(params BsonDocument[] rows)
		{
			using var db = new LiteDatabase(path);
			var collection = db.GetCollection<BsonDocument>("apiToken");
			foreach (var row in rows)
				collection.Insert(row);
			db.Checkpoint();
		}

		private string Inventory()
		{
			return string.Join("|", Directory.GetFiles(directory).OrderBy(x => x, StringComparer.Ordinal)
				.Select(x => Path.GetFileName(x) + ":" + Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(x)))));
		}

		private void RejectUnchanged()
		{
			var before = Inventory();
			Assert.IsFalse(NativeTokenSnapshotExporter.TryReadOfflineCopy(path, out var output, out var count));
			Assert.AreEqual(0, output.Length);
			Assert.AreEqual(0, count);
			Assert.IsTrue(before == Inventory(), "offline database bytes and inventory must not change");
		}

		[Test]
		public void RealLegacyTokensExportExactUtcRowsWithoutWrites()
		{
			var config = new ConfDb();
			config.Path.Value = path;
			string permanent, finite, expired;
			using (var db = new DbStore(config))
			{
				var manager = new TokenManager(db);
				permanent = manager.GenerateToken("permanent").Substring("permanent:".Length);
				finite = manager.GenerateToken("finite", TimeSpan.FromMinutes(10)).Substring("finite:".Length);
				expired = manager.GenerateToken("expired", TimeSpan.FromMinutes(-10)).Substring("expired:".Length);
				db.CleanFile();
			}
			DateTime finiteUtc, expiredUtc;
			using (var db = new LiteDatabase(new ConnectionString { Filename = path, ReadOnly = true }))
			{
				var rows = db.GetCollection<BsonDocument>("apiToken");
				finiteUtc = TokenManager.NormalizeExpiryUtc(rows.FindById("finite")["ValidUntil"].AsDateTime);
				expiredUtc = TokenManager.NormalizeExpiryUtc(rows.FindById("expired")["ValidUntil"].AsDateTime);
			}
			var before = Inventory();
			Assert.IsTrue(NativeTokenSnapshotExporter.TryReadOfflineCopy(path, out var output, out var count));
			try
			{
				Assert.AreEqual(3, count);
				// Use a boolean assertion to avoid disclosing token rows on failure.
				string expected = NativeTokenSnapshotExporter.Header +
					"expired\t" + expired + "\t" + expiredUtc.Ticks.ToString(CultureInfo.InvariantCulture) + "\n" +
					"finite\t" + finite + "\t" + finiteUtc.Ticks.ToString(CultureInfo.InvariantCulture) + "\n" +
					"permanent\t" + permanent + "\t3155378975999999999\n";
				Assert.IsTrue(Encoding.UTF8.GetString(output) == expected, "exact native snapshot bytes");
				Assert.IsTrue(finiteUtc > DateTime.UtcNow && expiredUtc < DateTime.UtcNow);
				Assert.IsTrue(before == Inventory(), "read-only export changed database");
			}
			finally { CryptographicOperations.ZeroMemory(output); }
		}

		[Test]
		public void UnicodeAndDateSentinelsHaveStableWireFormat()
		{
			Write(Row("رادیو", "token-a", DateTime.MinValue), Row("test", "token-b", DateTime.MaxValue));
			var before = Inventory();
			Assert.IsTrue(NativeTokenSnapshotExporter.TryReadOfflineCopy(path, out var output, out var count));
			try
			{
				Assert.AreEqual(2, count);
				Assert.IsTrue(Encoding.UTF8.GetString(output) ==
					NativeTokenSnapshotExporter.Header + "test\ttoken-b\t3155378975999999999\nرادیو\ttoken-a\t0\n");
				Assert.IsTrue(before == Inventory());
			}
			finally { CryptographicOperations.ZeroMemory(output); }
		}

		[Test]
		public void MissingAndMalformedSourcesFailClosed()
		{
			RejectUnchanged();
			using (var db = new LiteDatabase(path))
			{
				db.GetCollection<BsonDocument>("unrelated").Insert(new BsonDocument { ["_id"] = "x" });
				db.Checkpoint();
			}
			RejectUnchanged();
			Write(Row("valid", "token", DateTime.MaxValue), Row("invalid:uid", "other", DateTime.MaxValue));
			RejectUnchanged();
		}

		[Test]
		public void DuplicateTokensAndOverflowRejectEntireSnapshot()
		{
			Write(Row("one", "same", DateTime.MaxValue), Row("two", "same", DateTime.MaxValue));
			RejectUnchanged();
			using (var db = new LiteDatabase(path))
			{
				db.DropCollection("apiToken");
				db.Checkpoint();
			}
			Write(Enumerable.Range(0, NativeTokenSnapshotExporter.Capacity + 1)
				.Select(i => Row("user-" + i, "token-" + i, DateTime.MaxValue)).ToArray());
			RejectUnchanged();
		}
	}
}
