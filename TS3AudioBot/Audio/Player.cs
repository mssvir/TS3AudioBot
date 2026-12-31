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
using System.Threading.Tasks;
using TS3AudioBot.Config;
using TS3AudioBot.Helper;
using TS3AudioBot.ResourceFactories;
using TSLib;
using TSLib.Audio;
using TSLib.Helper;
using TSLib.Scheduler;

namespace TS3AudioBot.Audio
{
	public class Player : IDisposable
	{
		private const Codec SendCodec = Codec.OpusMusic;
		private readonly DedicatedTaskScheduler scheduler;
		private readonly ConfigValue<int> bitrateConfig;
		private readonly object bitrateGate = new object();
		// Player command state is confined to the bot scheduler. Producer-side
		// concurrent reads and publications have their own atomic generation.
		private object? pendingStart;
		private bool disposed;
		private EventHandler? sourceEndHandler;
		private EventHandler<SongInfoChanged>? sourceUpdateHandler;
		internal object? SourceAttachment { get; private set; }

		private sealed class SourceEndEvent : EventArgs
		{
			internal readonly object Attachment;
			internal readonly object Source;
			internal readonly EventArgs Event;
			internal SourceEndEvent(object attachment, object source, EventArgs args)
			{
				Attachment = attachment;
				Source = source;
				Event = args;
			}
		}

		public IPlayerSource? CurrentPlayerSource { get; private set; }
		public StallCheckPipe StallCheckPipe { get; }
		public VolumePipe VolumePipe { get; }
		public FfmpegProducer FfmpegProducer { get; }
		public PreciseTimedPipe TimePipe { get; }
		public PassiveMergePipe MergePipe { get; }
		public EncoderPipe EncoderPipe { get; }
		public IAudioPassiveConsumer? PlayerSink { get; private set; }

		public Player(ConfRoot confRoot, ConfBot config, DedicatedTaskScheduler scheduler, Id id)
			: this(confRoot, config, scheduler, id, NativeOpusEncoder.CreatePipe) { }

		internal Player(ConfRoot confRoot, ConfBot config, DedicatedTaskScheduler scheduler, Id id,
			Func<Codec, int, EncoderPipe> createEncoder, Func<IFfmpegProcess>? createProcess = null)
		{
			this.scheduler = scheduler;
			bitrateConfig = config.Audio.Bitrate;
			MergePipe = NativePcmMix.CreatePipe();

			FfmpegProducer = new FfmpegProducer(confRoot.Tools.Ffmpeg, scheduler, id,
				createProcess ?? FfmpegProcessFactory.CreateConfigured);
			StallCheckPipe = new StallCheckPipe();
			VolumePipe = NativePcmGain.CreatePipe();
			Volume = config.Audio.Volume.Default;
			EncoderPipe = createEncoder(SendCodec, ScaleBitrate(config.Audio.Bitrate));
			TimePipe = new PreciseTimedPipe(EncoderPipe, id) { ReadBufferSize = EncoderPipe.PacketSize };

			MergePipe.Into(TimePipe).Chain<CheckActivePipe>().Chain(StallCheckPipe).Chain(VolumePipe).Chain(EncoderPipe);
			bitrateConfig.Changed += OnBitrateChanged;
		}

		public void SetTarget(IAudioPassiveConsumer target)
		{
			PlayerSink = target;
			EncoderPipe.Chain(target);
		}

		private static int ScaleBitrate(int value) => Tools.Clamp(value, 1, 255) * 1000;

		private void OnBitrateChanged(object? sender, ConfigChangedEventArgs<int> e)
		{
			// A configuration publisher can already hold the delegate
			// snapshot when Dispose unsubscribes. Serialize that callback
			// with retirement, not with the audio read loop.
			lock (bitrateGate)
			{
				if (!disposed) EncoderPipe.Bitrate = ScaleBitrate(e.NewValue);
			}
		}

		public event AsyncEventHandler? OnSongEnd;
		public event AsyncEventHandler<SongInfoChanged>? OnSongUpdated;

		private bool IsCurrentSourceEvent(object? sender, EventArgs args)
			=> pendingStart == null && sender != null && ReferenceEquals(sender, CurrentPlayerSource) &&
				(!ReferenceEquals(sender, FfmpegProducer) || FfmpegProducer.IsCurrentEvent(args));

		private void TriggerSongEnd(object? attachment, object? o, EventArgs e) => scheduler.InvokeAsync(() =>
		{
			var current = SourceAttachment;
			return current != null && (attachment == null || ReferenceEquals(current, attachment)) && IsCurrentSourceEvent(o, e)
				? OnSongEnd.InvokeAsync(this, new SourceEndEvent(current, o!, e))
				: Task.CompletedTask;
		});

		internal bool IsCurrentEndEvent(EventArgs args)
			=> args is SourceEndEvent end && ReferenceEquals(SourceAttachment, end.Attachment) &&
				IsCurrentSourceEvent(end.Source, end.Event);

		// Always queue rather than inline a deferred natural EOF on the bot
		// scheduler. No new worker, and no recursion through command finally.
		internal Task PostCommand(Func<Task> action)
			=> Task.Factory.StartNew(action, CancellationToken.None, TaskCreationOptions.None, scheduler).Unwrap();
		private void TriggerSongUpdated(object? attachment, object? o, SongInfoChanged e) => scheduler.InvokeAsync(() =>
			SourceAttachment != null && (attachment == null || ReferenceEquals(SourceAttachment, attachment)) && IsCurrentSourceEvent(o, e)
				? OnSongUpdated.InvokeAsync(this, e) : Task.CompletedTask);

		public async Task Play(PlayResource res) { await TryPlay(res); }

		internal bool CancelPendingStart()
		{
			if (pendingStart == null) return false;
			Stop();
			return true;
		}

		internal async Task<bool> TryPlay(PlayResource res)
		{
			if (disposed) throw new ObjectDisposedException(nameof(Player));
			CancelPendingStart();
			var ticket = new object();
			pendingStart = ticket;
			try
			{
				var result = await FfmpegProducer.StartForPlayer(res.PlayUri, res.PlayInfo?.StartOffset,
					res is MediaPlayResource mres && mres.IsIcyStream);
				if (!ReferenceEquals(pendingStart, ticket)) return false;
				if (!result.Ok)
					throw Error.LocalStr("Unable to start audio source.");
				AttachSource(FfmpegProducer);
				pendingStart = null;
				return true;
			}
			catch (Exception ex)
			{
				// A failed, superseded operation must not stop or report failure
				// against the newer source. A current failure clears the player.
				if (!ReferenceEquals(pendingStart, ticket)) return false;
				Stop();
				if (ex is AudioBotException) throw;
				throw Error.Exception(ex).LocalStr("Unable to start audio source.");
			}
		}

		public void Play(IPlayerSource source)
		{
			if (disposed) throw new ObjectDisposedException(nameof(Player));
			CancelPendingStart();
			AttachSource(source);
		}

		private void AttachSource(IPlayerSource source)
		{
			var oldSource = CurrentPlayerSource;
			// Fence callbacks at registration, not at scheduler dispatch. The
			// same source object can be attached again while an old callback is
			// already queued or its previous delegate is still in flight.
			var attachment = new object();
			SourceAttachment = attachment;
			bool sourceChanged = !ReferenceEquals(oldSource, source);
			bool producerHasGeneration = ReferenceEquals(source, FfmpegProducer);
			if (sourceChanged) CleanSource(oldSource);
			else if (!producerHasGeneration) DetachSourceEvents(oldSource!);
			// The reusable FFmpeg producer already tags events with its own
			// generation. Keep its subscription during a same-source restart:
			// an event from the freshly published process may already be queued
			// before TryPlay finishes attaching it on the scheduler.
			if (sourceChanged || !producerHasGeneration)
			{
				object? eventAttachment = producerHasGeneration ? null : attachment;
				sourceEndHandler = (sender, args) => TriggerSongEnd(eventAttachment, sender, args);
				sourceUpdateHandler = (sender, args) => TriggerSongUpdated(eventAttachment, sender, args);
				source.OnSongEnd += sourceEndHandler;
				source.OnSongUpdated += sourceUpdateHandler;
			}
			if (sourceChanged)
			{
				MergePipe.Add(source);
				CurrentPlayerSource = source;
			}
			// Start Ticker
			TimePipe.AudioTimer.Reset();
			TimePipe.Paused = false;
		}

		private void DetachSourceEvents(IPlayerSource source)
		{
			if (sourceEndHandler != null) source.OnSongEnd -= sourceEndHandler;
			if (sourceUpdateHandler != null) source.OnSongUpdated -= sourceUpdateHandler;
			sourceEndHandler = null;
			sourceUpdateHandler = null;
		}

		private void CleanSource(IPlayerSource? source)
		{
			if (source is null)
				return;
			DetachSourceEvents(source);
			MergePipe.Remove(source);
			source.Dispose();
		}

		public void Stop()
		{
			pendingStart = null;
			SourceAttachment = null;
			var oldSource = CurrentPlayerSource;
			CurrentPlayerSource = null;
			if (MergePipe.Count == 0 || (oldSource != null && MergePipe.Count == 1))
				TimePipe.Paused = true;
			// Pending ICY may not have been attached yet.
			if (!ReferenceEquals(oldSource, FfmpegProducer)) FfmpegProducer.AudioStop();
			CleanSource(oldSource);
		}

		public void StopAll()
		{
			Stop();
			TimePipe.Paused = true;
			MergePipe.Dispose();
		}

		public TimeSpan? Length => CurrentPlayerSource?.Length;

		public TimeSpan? Position => CurrentPlayerSource?.Position;

		public Task Seek(TimeSpan position)
		{
			var current = CurrentPlayerSource;
			if (current == null) throw Error.LocalStr("No audio source is playing.");
			return current.Seek(position);
		}

		public float Volume
		{
			get => AudioValues.FactorToHumanVolume(VolumePipe.Volume);
			set => VolumePipe.Volume = AudioValues.HumanVolumeToFactor(value);
		}

		public bool Paused
		{
			get => TimePipe.Paused;
			set => TimePipe.Paused = value;
		}

		// Extras

		public void SetStall() => StallCheckPipe.SetStall();

		[Obsolete(AttributeStrings.UnderDevelopment)]
		public void MixInStreamOnce(IPlayerSource producer)
		{
			producer.OnSongEnd += (s, e) =>
			{
				MergePipe.Remove(producer);
				producer.Dispose();
			};
			MergePipe.Add(producer);
			TimePipe.Paused = false;
		}

		public void Dispose()
		{
			lock (bitrateGate)
			{
				if (disposed) return;
				disposed = true;
				bitrateConfig.Changed -= OnBitrateChanged;
			}
			StopAll();
			TimePipe.Dispose();
			FfmpegProducer.Dispose();
			EncoderPipe.Dispose();
		}
	}
}
