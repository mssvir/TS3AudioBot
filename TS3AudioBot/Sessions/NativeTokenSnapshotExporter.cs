// Licensed under the Open Software License v. 3.0.
using LiteDB;
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace TS3AudioBot.Sessions
{
	// Offline conversion bridge only. It never uses the live DbStore,
	// creates a collection, rotates a token, or logs row data. A trusted
	// migration controller must freeze writers, provide a consistent copy,
	// publish only to owner-private storage, and clear the returned bytes.
	// The native daemon does not depend on LiteDB or this managed helper.
	internal static class NativeTokenSnapshotExporter
	{
		internal const int Capacity = 128;
		internal const string Header = "MSSV_API_TOKENS_V1\n";
		private static readonly Encoding StrictUtf8 = new UTF8Encoding(false, true);

		private static bool Valid(string value, int bytes, bool uid)
		{
			if (value.Length == 0 || StrictUtf8.GetByteCount(value) > bytes)
				return false;
			foreach (char c in value)
				if (c <= 0x20 || c == 0x7f || (uid && c == ':'))
					return false;
			return true;
		}

		// No partial snapshot is returned on any invalid row or exception.
		// An absent token collection is an incompatible source, not a
		// silently empty successful export. Expired rows are preserved,
		// including the min/max DateTime sentinels, for native UTC checks.
		internal static bool TryReadOfflineCopy(string databasePath, out byte[] snapshot, out int count)
		{
			snapshot = Array.Empty<byte>();
			count = 0;
			byte[]? candidate = null;
			try
			{
				if (!File.Exists(databasePath))
					return false;
				var rows = new List<(string Uid, string Token, long Ticks)>();
				var uids = new HashSet<string>(StringComparer.Ordinal);
				var tokens = new HashSet<string>(StringComparer.Ordinal);
				using (var database = new LiteDatabase(new ConnectionString
				{
					Filename = Path.GetFullPath(databasePath),
					ReadOnly = true,
				}))
				{
					if (!database.CollectionExists("apiToken"))
						return false;
					foreach (var row in database.GetCollection<BsonDocument>("apiToken").FindAll())
					{
						if (rows.Count == Capacity || !row["_id"].IsString ||
							!row["Token"].IsString || !row["ValidUntil"].IsDateTime)
							return false;
						string uid = row["_id"].AsString;
						string token = row["Token"].AsString;
						if (!Valid(uid, 128, true) || !Valid(token, 256, false) ||
							!uids.Add(uid) || !tokens.Add(token))
							return false;
						long ticks = TokenManager.NormalizeExpiryUtc(row["ValidUntil"].AsDateTime).Ticks;
						rows.Add((uid, token, ticks));
					}
				}
				rows.Sort((a, b) => StringComparer.Ordinal.Compare(a.Uid, b.Uid));
				using var buffer = new MemoryStream(Header.Length + Capacity * (128 + 1 + 256 + 1 + 19 + 1));
				try
				{
					using (var writer = new StreamWriter(buffer, StrictUtf8, 1024, true))
					{
						writer.Write(Header);
						foreach (var row in rows)
						{
							writer.Write(row.Uid);
							writer.Write('\t');
							writer.Write(row.Token);
							writer.Write('\t');
							writer.Write(row.Ticks.ToString(CultureInfo.InvariantCulture));
							writer.Write('\n');
						}
					}
					candidate = buffer.ToArray();
				}
				finally
				{
					// Clear the owned serialization buffer even on failure.
					if (buffer.TryGetBuffer(out var bytes))
						CryptographicOperations.ZeroMemory(bytes.AsSpan());
				}
				snapshot = candidate;
				count = rows.Count;
				candidate = null;
				return true;
			}
			catch (Exception)
			{
				// No exception message can leak database content or paths.
				return false;
			}
			finally
			{
				if (candidate != null)
					CryptographicOperations.ZeroMemory(candidate);
			}
		}
	}
}
