// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017  TS3AudioBot contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using System;
using System.Threading;
using NLog;
using TS3AudioBot.Audio;
using TS3AudioBot.CommandSystem.CommandResults;

namespace TS3AudioBot.ResourceFactories
{
	public class PlayResource : IAudioResourceResult, IMetaContainer
	{
		private static readonly Logger Log = LogManager.GetCurrentClassLogger();
		// Only trusted in-assembly resolvers may supply an ownership capability.
		// Public path metadata is never authority to remove a file.
		private IDisposable? unpublishedArtifact;

		public AudioResource AudioResource { get; }
		public string PlayUri { get; }
		public PlayInfo? PlayInfo { get; set; }
		public SongInfo? SongInfo { get; set; }

		/// <summary>
		/// Legacy temporary-file metadata; not proof of ownership.
		/// </summary>
		public bool IsTemporaryFile { get; set; }

		/// <summary>
		/// Legacy temporary-file path metadata; never used as deletion authority.
		/// </summary>
		public string? TemporaryFilePath { get; set; }

		/// <summary>
		/// Creates a new PlayResource with the specified URI and metadata.
		/// The URI is stored as-is without any modification, ensuring HLS manifests
		/// and other special URLs are passed through to the player unchanged.
		/// </summary>
		/// <param name="uri">The playback URI (direct media URL or HLS manifest)</param>
		/// <param name="baseData">Base audio resource metadata</param>
		/// <param name="playInfo">Optional playback information (e.g., start offset)</param>
		/// <param name="songInfo">Optional song metadata (title, artist, etc.)</param>
		public PlayResource(string uri, AudioResource baseData, PlayInfo? playInfo = null, SongInfo? songInfo = null)
		{
			AudioResource = baseData;
			// Store URI without modification - HLS manifests and other URLs are passed through as-is
			PlayUri = uri;
			PlayInfo = playInfo;
			SongInfo = songInfo;
		}

		// The resolver supplies a capability, never a caller-selected deletion path.
		// Until transferred, exactly one consumer can retire this unpublished result.
		internal static PlayResource FromOwnedArtifact(string uri, AudioResource baseData, IDisposable artifact,
			PlayInfo? playInfo = null, SongInfo? songInfo = null)
		{
			if (artifact is null) throw new ArgumentNullException(nameof(artifact));
			return new PlayResource(uri, baseData, playInfo, songInfo) { unpublishedArtifact = artifact };
		}

		internal IDisposable? TakeOwnedTemporaryArtifact() => Interlocked.Exchange(ref unpublishedArtifact, null);

		internal void RetireUnpublishedArtifact()
		{
			try { TakeOwnedTemporaryArtifact()?.Dispose(); }
			catch (Exception ex) { Log.Warn(ex, "Failed to retire unpublished temporary artifact"); }
		}

		/// <summary>
		/// Legacy compatibility method. Public path metadata cannot authorize deletion,
		/// and a plugin cannot retire an artifact that may be in use by playback.
		/// </summary>
		public void CleanupTemporaryFile() { }

		public override string ToString() => AudioResource.ToString();
	}
}
