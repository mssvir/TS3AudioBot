// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017  TS3AudioBot contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using TS3AudioBot.Config;
using TS3AudioBot.Environment;
using TS3AudioBot.Helper;
using TS3AudioBot.Localization;
using TS3AudioBot.Playlists;
using TS3AudioBot.ResourceFactories;
using TSLib.Helper;

namespace TS3AudioBot.Audio
{
	/// <summary>Provides a convenient inferface for enqueing, playing and registering song events.</summary>
	public class PlayManager
	{
		private static readonly NLog.Logger Log = NLog.LogManager.GetCurrentClassLogger();

		private readonly ConfBot confBot;
		private readonly Player playerConnection;
		private readonly PlaylistManager playlistManager;
		private readonly ResolveContext resourceResolver;
		private readonly Stats stats;

		// All command transitions run on the bot scheduler; async continuations
		// retain their ticket rather than taking ownership again after an await.
		private object? activeCommand;
		private object commandGeneration = new object();
		private object? currentAttachment;
		private EventArgs? deferredEnd;

		private void ClearPlayData()
		{
			CurrentPlayData = null;
			currentAttachment = null;
		}
		private bool IsCurrent(object ticket) => ReferenceEquals(commandGeneration, ticket);
		private async Task RunCommand(Func<object, Task> action)
		{
			var ticket = new object();
			commandGeneration = activeCommand = ticket;
			try
			{
				if (playerConnection.CancelPendingStart()) ClearPlayData();
				await action(ticket);
			}
			catch (Exception) when (!IsCurrent(ticket))
			{
				// A superseded command cannot report a stale error or retry a song.
			}
			finally
			{
				if (ReferenceEquals(activeCommand, ticket))
				{
					activeCommand = null;
					var ended = deferredEnd;
					deferredEnd = null;
					if (ended != null && playerConnection.IsCurrentEndEvent(ended))
					{
						_ = playerConnection.PostCommand(async () =>
						{
							if (!playerConnection.IsCurrentEndEvent(ended)) return;
							try { await SongStoppedEvent(playerConnection, ended); }
							catch (Exception ex) { Log.Warn(ex, "Deferred song end failed"); }
						});
					}
				}
			}
		}

		public PlayInfoEventArgs? CurrentPlayData { get; private set; }
		public bool IsPlaying => CurrentPlayData != null;

		public event AsyncEventHandler<PlayInfoEventArgs>? OnResourceUpdated;
		public event AsyncEventHandler<PlayInfoEventArgs>? BeforeResourceStarted;
		public event AsyncEventHandler<PlayInfoEventArgs>? AfterResourceStarted;
		public event AsyncEventHandler<SongEndEventArgs>? ResourceStopped;
		public event AsyncEventHandler? PlaybackStopped;

		public PlayManager(ConfBot config, Player playerConnection, PlaylistManager playlistManager, ResolveContext resourceResolver, Stats stats)
		{
			confBot = config;
			this.playerConnection = playerConnection;
			this.playlistManager = playlistManager;
			this.resourceResolver = resourceResolver;
			this.stats = stats;
		}

		public Task Enqueue(InvokerData invoker, AudioResource ar, PlayInfo? meta = null) => Enqueue(invoker, new PlaylistItem(ar, meta));
		public async Task Enqueue(InvokerData invoker, string message, string? audioType = null, PlayInfo? meta = null)
		{
			PlayResource playResource;
			try { playResource = await resourceResolver.Load(message, audioType); }
			catch
			{
				stats.TrackSongLoad(audioType, false, true);
				throw;
			}
			PlaylistItem item;
			try { item = PlaylistItem.From(playResource).MergeMeta(meta); }
			finally { playResource.RetireUnpublishedArtifact(); }
			await Enqueue(invoker, item);
		}
		public Task Enqueue(InvokerData invoker, IEnumerable<PlaylistItem> items)
		{
			var startOff = playlistManager.CurrentList.Items.Count;
			playlistManager.Queue(items.Select(x => UpdateItem(invoker, x)));
			return PostEnqueue(invoker, startOff);
		}
		public Task Enqueue(InvokerData invoker, PlaylistItem item)
		{
			var startOff = playlistManager.CurrentList.Items.Count;
			playlistManager.Queue(UpdateItem(invoker, item));
			return PostEnqueue(invoker, startOff);
		}

		private static PlaylistItem UpdateItem(InvokerData invoker, PlaylistItem item)
		{
			item.PlayInfo ??= new PlayInfo();
			item.PlayInfo.ResourceOwnerUid = invoker.ClientUid;
			return item;
		}

		private async Task PostEnqueue(InvokerData invoker, int startIndex)
		{
			if (IsPlaying || activeCommand != null)
				return;
			await RunCommand(ticket =>
			{
				playlistManager.Index = startIndex;
				return StartCurrent(invoker, ticket);
			});
		}

		/// <summary>Tries to play the passed <see cref="AudioResource"/></summary>
		/// <param name="invoker">The invoker of this resource. Used for responses and association.</param>
		/// <param name="ar">The resource to load and play.</param>
		/// <param name="meta">Allows overriding certain settings for the resource. Can be null.</param>
		/// <returns>Ok if successful, or an error message otherwise.</returns>
		public Task Play(InvokerData invoker, AudioResource ar, PlayInfo? meta = null)
			=> RunCommand(ticket => PlayResolved(invoker, ar, meta, ticket));

		private async Task PlayResolved(InvokerData invoker, AudioResource ar, PlayInfo? meta, object ticket)
		{
			if (ar is null)
				throw new ArgumentNullException(nameof(ar));

			PlayResource playResource;
			try { playResource = await resourceResolver.Load(ar); }
			catch
			{
				stats.TrackSongLoad(ar.AudioType, false, true);
				throw;
			}
			if (IsCurrent(ticket)) await PlayResolved(invoker, playResource.MergeMeta(meta), ticket);
			else playResource.RetireUnpublishedArtifact();
		}

		/// <summary>Tries to play the passed link.</summary>
		/// <param name="invoker">The invoker of this resource. Used for responses and association.</param>
		/// <param name="link">The link to resolve, load and play.</param>
		/// <param name="audioType">The associated resource type string to a factory.</param>
		/// <param name="meta">Allows overriding certain settings for the resource. Can be null.</param>
		/// <returns>Ok if successful, or an error message otherwise.</returns>
		public Task Play(InvokerData invoker, string link, string? audioType = null, PlayInfo? meta = null)
			=> RunCommand(ticket => PlayResolved(invoker, link, audioType, meta, ticket));

		private async Task PlayResolved(InvokerData invoker, string link, string? audioType, PlayInfo? meta, object ticket)
		{
			PlayResource playResource;
			try { playResource = await resourceResolver.Load(link, audioType); }
			catch
			{
				stats.TrackSongLoad(audioType, false, true);
				throw;
			}
			if (IsCurrent(ticket)) await PlayResolved(invoker, playResource.MergeMeta(meta), ticket);
			else playResource.RetireUnpublishedArtifact();
		}

		public Task Play(InvokerData invoker, IEnumerable<PlaylistItem> items, int index = 0)
			=> RunCommand(ticket => PlayItems(invoker, items, index, ticket));

		private Task PlayItems(InvokerData invoker, IEnumerable<PlaylistItem> items, int index, object ticket)
		{
			playlistManager.Clear();
			playlistManager.Queue(items.Select(x => UpdateItem(invoker, x)));
			playlistManager.Index = index;
			return StartCurrent(invoker, ticket);
		}

		public Task Play(InvokerData invoker, PlaylistItem item)
			=> RunCommand(ticket => PlayItem(invoker, item, ticket));

		private Task PlayItem(InvokerData invoker, PlaylistItem item, object ticket)
		{
			if (item is null)
				throw new ArgumentNullException(nameof(item));

			if (item.AudioResource is null)
				throw new Exception("Invalid playlist item");
			playlistManager.Clear();
			playlistManager.Queue(item);
			playlistManager.Index = 0;
			return StartResource(invoker, item, ticket);
		}

		public Task Play(InvokerData invoker) => RunCommand(ticket => StartCurrent(invoker, ticket));

		/// <summary>Plays the passed <see cref="PlayResource"/></summary>
		/// <param name="invoker">The invoker of this resource. Used for responses and association.</param>
		/// <param name="play">The associated resource type string to a factory.</param>
		/// <param name="meta">Allows overriding certain settings for the resource.</param>
		/// <returns>Ok if successful, or an error message otherwise.</returns>
		public Task Play(InvokerData invoker, PlayResource play)
			=> RunCommand(ticket => PlayResolved(invoker, play, ticket));

		private Task PlayResolved(InvokerData invoker, PlayResource play, object ticket)
		{
			try
			{
				playlistManager.Clear();
				playlistManager.Queue(PlaylistItem.From(play));
				playlistManager.Index = 0;
				stats.TrackSongLoad(play.AudioResource.AudioType, true, true);
			}
			catch
			{
				play?.RetireUnpublishedArtifact();
				throw;
			}
			return StartResource(invoker, play, ticket);
		}

		private async Task StartResource(InvokerData invoker, PlaylistItem item, object ticket)
		{
			PlayResource playResource;
			try { playResource = await resourceResolver.Load(item.AudioResource); }
			catch
			{
				stats.TrackSongLoad(item.AudioResource.AudioType, false, false);
				throw;
			}
			stats.TrackSongLoad(item.AudioResource.AudioType, true, false);
			if (IsCurrent(ticket)) await StartResource(invoker, playResource.MergeMeta(item.PlayInfo), ticket);
			else playResource.RetireUnpublishedArtifact();
		}

		// A later synchronous hook failure must not abandon earlier asynchronous
		// hooks that may still use the unpublished resource. Preserve the existing
		// stop-on-synchronous-error ordering, but drain all already invoked hooks.
		private async Task InvokeBeforeResourceStarted(PlayInfoEventArgs info)
		{
			var handlers = BeforeResourceStarted;
			if (handlers == null) return;
			var invocation = handlers.GetInvocationList();
			if (invocation.Length == 1)
			{
				await ((AsyncEventHandler<PlayInfoEventArgs>)invocation[0])(this, info);
				return;
			}

			var pending = new List<Task>(invocation.Length);
			try
			{
				foreach (AsyncEventHandler<PlayInfoEventArgs> handler in invocation)
					pending.Add(handler(this, info) ?? throw new InvalidOperationException("Before-resource hook returned no task"));
			}
			catch
			{
				try { await Task.WhenAll(pending); }
				catch (Exception ex) { Log.Debug(ex, "Earlier before-resource hook also failed"); }
				throw;
			}
			await Task.WhenAll(pending);
		}

		private async Task StartResource(InvokerData invoker, PlayResource play, object ticket)
		{
			bool startAttempted = false;
			try
			{
				if (!IsCurrent(ticket)) return;
				var sourceLink = resourceResolver.RestoreLink(play.AudioResource);
				var playInfo = new PlayInfoEventArgs(invoker, play, sourceLink);
				await InvokeBeforeResourceStarted(playInfo);
				if (!IsCurrent(ticket)) return;

				if (string.IsNullOrWhiteSpace(play.PlayUri))
				{
					Log.Error("Internal resource error: link is empty (resource:{0})", play);
					throw Error.LocalStr(strings.error_playmgr_internal_error);
				}

				Log.Debug("AudioResource start: {0}", play);
				// Once start is attempted, only a future producer owner with confirmed
				// process termination may retire the artifact. Do not infer safety
				// from a failed start, exception or superseded player attachment.
				startAttempted = true;
				try { if (!await playerConnection.TryPlay(play) || !IsCurrent(ticket)) return; }
				catch (AudioBotException ex)
				{
					if (!IsCurrent(ticket)) return;
					if (playerConnection.CurrentPlayerSource == null) ClearPlayData();
					Log.Error("Error return from player: {0}", ex.Message);
					throw Error.Exception(ex).LocalStr(strings.error_playmgr_internal_error);
				}

				playerConnection.Volume = Tools.Clamp(playerConnection.Volume, confBot.Audio.Volume.Min, confBot.Audio.Volume.Max);
				CurrentPlayData = playInfo; // TODO meta as readonly
				currentAttachment = playerConnection.SourceAttachment;
				await AfterResourceStarted.InvokeAsync(this, playInfo);
			}
			finally
			{
				if (!startAttempted) play?.RetireUnpublishedArtifact();
			}
		}

		private async Task StartCurrent(InvokerData invoker, object ticket, bool manually = true)
		{
			var pli = playlistManager.Current;
			if (pli is null)
				throw Error.LocalStr(strings.error_playlist_is_empty);
			try
			{
				await StartResource(invoker, pli, ticket);
			}
			catch (AudioBotException ex)
			{
				Log.Warn("Skipping: {0} because {1}", pli, ex.Message);
				if (IsCurrent(ticket)) await NextCore(invoker, manually, ticket);
			}
		}

		public Task Next(InvokerData invoker, bool manually = true)
			=> RunCommand(ticket => NextCore(invoker, manually, ticket));

		private async Task NextCore(InvokerData invoker, bool manually, object ticket)
		{
			PlaylistItem? pli = null;
			for (int i = 0; i < 10 && IsCurrent(ticket); i++)
			{
				pli = playlistManager.Next(manually);
				if (pli is null) break;
				try
				{
					await StartResource(invoker, pli, ticket);
					return;
				}
				catch (AudioBotException ex) { Log.Warn("Skipping: {0} because {1}", pli, ex.Message); }
			}
			if (!IsCurrent(ticket)) return;
			if (pli is null)
				throw Error.LocalStr(strings.info_playmgr_no_next_song);
			else
				throw Error.LocalStr(string.Format(strings.error_playmgr_many_songs_failed, "!next"));
		}

		public Task Previous(InvokerData invoker, bool manually = true)
			=> RunCommand(ticket => PreviousCore(invoker, manually, ticket));

		private async Task PreviousCore(InvokerData invoker, bool manually, object ticket)
		{
			PlaylistItem? pli = null;
			for (int i = 0; i < 10 && IsCurrent(ticket); i++)
			{
				pli = playlistManager.Previous(manually);
				if (pli is null) break;
				try
				{
					await StartResource(invoker, pli, ticket);
					return;
				}
				catch (AudioBotException ex) { Log.Warn("Skipping: {0} because {1}", pli, ex.Message); }
			}
			if (!IsCurrent(ticket)) return;
			if (pli is null)
				throw Error.LocalStr(strings.info_playmgr_no_previous_song);
			else
				throw Error.LocalStr(string.Format(strings.error_playmgr_many_songs_failed, "!previous"));
		}

		public Task SongStoppedEvent(object? sender, EventArgs e)
		{
			// A short track can end while an async before/after hook is
			// running. Coalesce only a validated natural EOF, then recheck
			// its source identity when the active command has finished.
			bool owned = playerConnection.IsCurrentEndEvent(e);
			if (ReferenceEquals(sender, playerConnection) && !owned) return Task.CompletedTask;
			if (activeCommand != null)
			{
				if (owned) deferredEnd = e;
				return Task.CompletedTask;
			}
			return RunCommand(ticket => StopInternal(true, ticket));
		}

		public Task Stop() => RunCommand(ticket => StopInternal(false, ticket));

		private async Task StopInternal(bool songEndedByCallback, object ticket)
		{
			if (!songEndedByCallback)
			{
				playerConnection.Stop();
				ClearPlayData();
			}
			await ResourceStopped.InvokeAsync(this, new SongEndEventArgs(songEndedByCallback));
			if (!IsCurrent(ticket)) return;

			if (songEndedByCallback)
			{
				try
				{
					await NextCore(CurrentPlayData?.Invoker ?? InvokerData.Anonymous, false, ticket);
					return;
				}
				catch (AudioBotException ex) { Log.Info("Song queue ended: {0}", ex.Message); }
			}
			if (!IsCurrent(ticket)) return;
			if (songEndedByCallback) playerConnection.Stop();
			ClearPlayData();
			PlaybackStopped?.Invoke(this, EventArgs.Empty);
		}

		public async Task Update(SongInfoChanged newInfo)
		{
			var data = CurrentPlayData;
			if (data is null || currentAttachment == null || !ReferenceEquals(currentAttachment, playerConnection.SourceAttachment))
				return;
			if (newInfo.Title != null)
				data.ResourceData.ResourceTitle = newInfo.Title;
			// further properties...
			try
			{
				await OnResourceUpdated.InvokeAsync(this, data);
			}
			catch (AudioBotException ex)
			{
				Log.Warn(ex, "Error in OnResourceUpdated event.");
			}
		}

		public static PlayInfo? ParseAttributes(string[] attrs)
		{
			if (attrs is null || attrs.Length == 0)
				return null;

			var meta = new PlayInfo();
			foreach (var attr in attrs)
			{
				if (attr.StartsWith("@"))
				{
					meta.StartOffset = TextUtil.ParseTime(attr.Substring(1));
				}
			}
			return meta;
		}
	}
}
