// KBTS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2024 KBTS3AudioBot contributors
// https://github.com/scheissegalo/KBTS3AudioBot
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using Newtonsoft.Json.Linq;
using System;
using System.Net.Http;
using System.Threading.Tasks;
using System.Xml;

namespace whatIsPlaying
{
	internal class YouTube
	{
		private static readonly HttpClient httpClient = new HttpClient(new HttpClientHandler { AllowAutoRedirect = false });
		private const string ApiKeyEnvironmentVariable = "TS3AUDIOBOT_YOUTUBE_API_KEY";
		public static int requests = 0;

		public static async Task<string> GetTitleFromUrlAsync(string videoUrl)
		{
			string apiKey = Environment.GetEnvironmentVariable(ApiKeyEnvironmentVariable);
			if (string.IsNullOrWhiteSpace(apiKey))
				return null;
			string videoId = GetVideoIdFromUrl(videoUrl);
			if (videoId == null)
				return null;
				//throw new ArgumentException("Invalid YouTube video URL.");

			string apiUrl = $"https://www.googleapis.com/youtube/v3/videos?id={Uri.EscapeDataString(videoId)}&part=snippet,contentDetails";

			using (var request = new HttpRequestMessage(HttpMethod.Get, apiUrl))
			{
				request.Headers.Add("x-goog-api-key", apiKey);
				requests++;
				using var response = await httpClient.SendAsync(request);
				response.EnsureSuccessStatusCode();
				var json = JObject.Parse(await response.Content.ReadAsStringAsync());

				var contentDetails = json["items"]?[0]?["contentDetails"];
				var snippet = json["items"]?[0]?["snippet"];

				string title = (string)snippet?["title"];
				string duration = (string)contentDetails?["duration"];
				string durationFormatted = ParseYouTubeDuration(duration);

				string formattedOutput = $"[b][color=black]YOU[/color][color=red]TUBE[/color][/b] - {title} | Duration: {durationFormatted} - [url={videoUrl}](LINK)[/url]";
				return formattedOutput ?? "Title Not Found";
			}
		}

		public static string ParseYouTubeDuration(string duration)
		{
			var parsedDuration = XmlConvert.ToTimeSpan(duration);
			return $"{parsedDuration.Hours:D2};{parsedDuration.Minutes:D2};{parsedDuration.Seconds:D2}";
		}

		private static string GetVideoIdFromUrl(string url)
		{
			var uri = new Uri(url);
			if (uri.Host.Contains("youtu.be"))
			{
				return uri.AbsolutePath.Trim('/');
			}
			else if (uri.Host.Contains("youtube.com"))
			{
				var query = System.Web.HttpUtility.ParseQueryString(uri.Query);
				return query["v"];
			}
			return null;
		}

	}
}
