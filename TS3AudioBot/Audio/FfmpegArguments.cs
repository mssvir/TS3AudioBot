// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Licensed under the Open Software License v. 3.0.

using System;
using System.Collections.Generic;
using System.Globalization;

namespace TS3AudioBot.Audio
{
	// A single argument-vector contract for managed ProcessStartInfo and native argv.
	// Keep the legacy seek placement and PCM output settings; never parse a shell string.
	internal static class FfmpegArguments
	{
		public static IReadOnlyList<string> ForUrl(string url, TimeSpan offset)
		{
			if (url == null)
				throw new ArgumentNullException(nameof(url));
			var arguments = new List<string>(18);
			string? seek = offset > TimeSpan.Zero
				? offset.ToString(@"hh\:mm\:ss\.fff", CultureInfo.InvariantCulture)
				: null;
			if (seek != null)
			{
				arguments.Add("-ss");
				arguments.Add(seek);
			}
			AppendPcmArguments(arguments, url);
			if (seek != null)
			{
				arguments.Add("-ss");
				arguments.Add(seek);
			}
			return arguments.AsReadOnly();
		}

		public static IReadOnlyList<string> ForIcy()
		{
			var arguments = new List<string>(14);
			AppendPcmArguments(arguments, "pipe:0");
			return arguments.AsReadOnly();
		}

		// Preserve the production-compatible HLS option order, including
		// post-input seek and sequential segment handling. Each value is literal.
		public static IReadOnlyList<string> ForHls(string url, TimeSpan offset, string? cookieFile,
			IReadOnlyList<string> customOptions)
		{
			if (url == null) throw new ArgumentNullException(nameof(url));
			var arguments = new List<string> {
				"-hide_banner", "-nostats", "-threads", "1",
				"-http_persistent", "0", "-multiple_requests", "0", "-fflags", "+discardcorrupt",
				"-headers", "User-Agent: Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36\r\nReferer: https://www.youtube.com/\r\n"
			};
			if (!string.IsNullOrEmpty(cookieFile))
				arguments.AddRange(new[] { "-cookies", cookieFile });
			if (offset <= TimeSpan.Zero)
				arguments.AddRange(new[] { "-live_start_index", "0" });
			arguments.AddRange(customOptions);
			arguments.AddRange(new[] { "-i", url, "-ss",
				(offset > TimeSpan.Zero ? offset : TimeSpan.Zero).ToString(@"hh\:mm\:ss\.fff", CultureInfo.InvariantCulture),
				"-ac", "2", "-ar", "48000", "-f", "s16le", "-acodec", "pcm_s16le", "pipe:1" });
			return arguments.AsReadOnly();
		}

		// The existing administrator-supplied HLS option string is not a shell
		// command. Preserve double-quoted arguments and backslash/quote escaping
		// as used by ProcessStartInfo; reject ambiguous or oversized input.
		public static bool TryParseHlsOptions(string? value, out IReadOnlyList<string> result)
		{
			result = Array.Empty<string>();
			if (string.IsNullOrWhiteSpace(value)) return true;
			if (value.Length > 8192 || value.IndexOfAny(new[] { '\0', '\n', '\r', '|', ';', '\x60', '&' }) >= 0
				|| value.Contains("$(") || value.Contains("${") || value.Contains(".."))
				return false;
			var items = new List<string>();
			var token = new System.Text.StringBuilder();
			bool quoted = false, started = false;
			for (int i = 0; i < value.Length;)
			{
				char c = value[i];
				if (!quoted && (c == ' ' || c == '\t'))
				{
					if (started) { items.Add(token.ToString()); token.Clear(); started = false; }
					i++;
					continue;
				}
				started = true;
				if (c == '\\')
				{
					int begin = i;
					while (i < value.Length && value[i] == '\\') i++;
					int count = i - begin;
					if (i < value.Length && value[i] == '"')
					{
						token.Append('\\', count / 2);
						if ((count & 1) != 0) { token.Append('"'); i++; }
						else { quoted = !quoted; i++; }
					}
					else token.Append('\\', count);
					continue;
				}
				if (c == '"') quoted = !quoted;
				else token.Append(c);
				i++;
			}
			if (quoted) return false;
			if (started) items.Add(token.ToString());
			if (items.Count > 128) return false;
			result = items.AsReadOnly();
			return true;
		}

		private static void AppendPcmArguments(List<string> arguments, string input)
		{
			arguments.AddRange(new[] {
				"-hide_banner", "-nostats", "-threads", "1", "-i", input,
				"-ac", "2", "-ar", "48000", "-f", "s16le", "-acodec", "pcm_s16le", "pipe:1"
			});
		}
	}
}
