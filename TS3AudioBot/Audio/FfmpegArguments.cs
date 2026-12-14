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

		private static void AppendPcmArguments(List<string> arguments, string input)
		{
			arguments.AddRange(new[] {
				"-hide_banner", "-nostats", "-threads", "1", "-i", input,
				"-ac", "2", "-ar", "48000", "-f", "s16le", "-acodec", "pcm_s16le", "pipe:1"
			});
		}
	}
}
