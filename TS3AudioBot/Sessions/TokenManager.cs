// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017  TS3AudioBot contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using LiteDB;
using System;
using System.Collections.Generic;
using TS3AudioBot.Helper;
using TSLib.Helper;

namespace TS3AudioBot.Sessions
{
	public class TokenManager
	{
		private const string TokenFormat = "{0}:{1}";

		private const string ApiTokenTable = "apiToken";
		private readonly ILiteCollection<DbApiToken> dbTokenList;
		// One manager owns its in-memory and durable token state. Serialize
		// lookup, expiry and rotation; publish only after persistence succeeds.
		private readonly object tokenSync = new object();
		private readonly Dictionary<string, ApiToken> dbTokenCache = new Dictionary<string, ApiToken>();

		public TokenManager(DbStore database)
		{
			dbTokenList = database.GetCollection<DbApiToken>(ApiTokenTable);
			dbTokenList.EnsureIndex(x => x.UserUid, true);
			dbTokenList.EnsureIndex(x => x.Token, true);
		}

		public string GenerateToken(string authId, TimeSpan? timeout = null)
		{
			if (string.IsNullOrEmpty(authId))
				throw new ArgumentNullException(nameof(authId));

			lock (tokenSync)
			{
				var token = new ApiToken(
					TextUtil.GenToken(ApiToken.TokenLen),
					AddTimeSpanSafe(Tools.Now, timeout ?? ApiToken.DefaultTokenTimeout));

				dbTokenList.Upsert(new DbApiToken
				{
					UserUid = authId,
					Token = token.Value,
					ValidUntil = token.Timeout
				});

				dbTokenCache[authId] = token;
				return string.Format(TokenFormat, authId, token.Value);
			}
		}

		private static DateTime AddTimeSpanSafe(DateTime dateTime, TimeSpan addSpan)
		{
			if (addSpan == TimeSpan.MaxValue)
				return DateTime.MaxValue;
			if (addSpan == TimeSpan.MinValue)
				return DateTime.MinValue;
			if (dateTime == DateTime.MaxValue)
				return DateTime.MaxValue;

			try
			{
				return dateTime + addSpan;
			}
			catch (ArgumentOutOfRangeException)
			{
				return addSpan >= TimeSpan.Zero ? DateTime.MaxValue : DateTime.MinValue;
			}
		}

		internal ApiToken? GetToken(string authId)
		{
			lock (tokenSync)
			{
				if (dbTokenCache.TryGetValue(authId, out var token)
					&& token.ApiTokenActive)
					return token;

				var dbToken = dbTokenList.FindById(authId);
				if (dbToken is null || dbToken.Token is null)
					return null;

				// LiteDB can materialize BSON UTC timestamps as local DateTime values.
				// Compare and cache UTC instants, preserving the unlimited sentinel.
				var expiresUtc = NormalizeExpiryUtc(dbToken.ValidUntil);
				if (expiresUtc < Tools.Now)
				{
					dbTokenList.Delete(authId);
					dbTokenCache.Remove(authId);
					return null;
				}

				token = new ApiToken(dbToken.Token, expiresUtc);
				dbTokenCache[authId] = token;
				return token;
			}
		}

		internal static DateTime NormalizeExpiryUtc(DateTime value)
		{
			// LiteDB preserves MaxValue as its special unlimited-date value.
			if (value == DateTime.MaxValue || value == DateTime.MinValue)
				return DateTime.SpecifyKind(value, DateTimeKind.Utc);
			return value.Kind == DateTimeKind.Local
				? value.ToUniversalTime()
				: DateTime.SpecifyKind(value, DateTimeKind.Utc);
		}

		private class DbApiToken
		{
			[BsonId]
			public string? UserUid { get; set; }
			public string? Token { get; set; }
			public DateTime ValidUntil { get; set; }
		}
	}
}
