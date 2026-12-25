// Licensed under the Open Software License v. 3.0.
#if NET10_0
using NUnit.Framework;
using System;
using System.Data.SQLite;
using System.IO;
using TS3AudioBot.Plugins;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class Runtime10DependencyTests
	{
		private string directory;

		[SetUp]
		public void Prepare()
		{
			Assert.AreEqual(10, Environment.Version.Major, "exact supported runtime");
			directory = Path.Combine(Path.GetTempPath(), "audiobot-runtime10-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
		}

		[TearDown]
		public void Cleanup()
		{
			if (directory != null && Directory.Exists(directory)) Directory.Delete(directory, true);
		}

		[Test]
		public void SqliteNativeProviderPersistsCommittedRowsAndRollsBackAbortedRows()
		{
			string path = Path.Combine(directory, "fixture.sqlite");
			string connectionString = new SQLiteConnectionStringBuilder
			{
				DataSource = path,
				Version = 3,
				Pooling = false,
			}.ConnectionString;
			using (var connection = new SQLiteConnection(connectionString))
			{
				connection.Open();
				using var command = connection.CreateCommand();
				command.CommandText = "CREATE TABLE fixture (id INTEGER PRIMARY KEY, value TEXT NOT NULL)";
				command.ExecuteNonQuery();
				using (var transaction = connection.BeginTransaction())
				{
					command.Transaction = transaction;
					command.CommandText = "INSERT INTO fixture (id,value) VALUES (1,@value)";
					command.Parameters.AddWithValue("@value", "synthetic");
					Assert.AreEqual(1, command.ExecuteNonQuery());
					transaction.Commit();
				}
				using (var transaction = connection.BeginTransaction())
				{
					command.Transaction = transaction;
					command.CommandText = "DELETE FROM fixture WHERE id=1";
					command.Parameters.Clear();
					Assert.AreEqual(1, command.ExecuteNonQuery());
					transaction.Rollback();
				}
			}
			using var reopened = new SQLiteConnection(connectionString);
			reopened.Open();
			using var read = reopened.CreateCommand();
			read.CommandText = "SELECT value FROM fixture WHERE id=1";
			Assert.AreEqual("synthetic", read.ExecuteScalar());
			read.CommandText = "PRAGMA integrity_check";
			Assert.AreEqual("ok", read.ExecuteScalar());
		}

		[Test]
		public void ActualSourcePluginLoaderCompilesAndRecognizesSyntheticCorePlugin()
		{
			var path = Path.Combine(directory, "RuntimeFixture.cs");
			File.WriteAllText(path, @"using TS3AudioBot.Plugins;
public sealed class RuntimeFixture : ICorePlugin {
    public void Initialize() {}
    public void Dispose() {}
}");
			// Preparation only; no plugin is started, no bots or services are created.
			var plugin = new Plugin(null, null, null, new FileInfo(path), 1);
			try
			{
				Assert.AreEqual(PluginResponse.Ok, plugin.Load());
				Assert.AreEqual(PluginType.CorePlugin, plugin.Type);
				Assert.AreEqual(PluginStatus.Ready, plugin.CheckStatus(null));
				Assert.AreEqual(PluginResponse.Ok, plugin.Load(), "unchanged source cache");
			}
			finally { plugin.Unload(); }
		}

		[Test]
		public void ActualSourcePluginLoaderRejectsInvalidSource()
		{
			var path = Path.Combine(directory, "InvalidFixture.cs");
			File.WriteAllText(path, "public sealed class InvalidFixture { this is invalid C#; }");
			var plugin = new Plugin(null, null, null, new FileInfo(path), 2);
			try
			{
				Assert.AreEqual(PluginResponse.CompileError, plugin.Load());
				Assert.AreEqual(PluginStatus.Error, plugin.CheckStatus(null));
			}
			finally { plugin.Unload(); }
		}
	}
}
#endif
