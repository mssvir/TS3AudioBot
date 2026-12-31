// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.Audio;
using TS3AudioBot;
using TS3AudioBot.Config;
using TSLib;
using TSLib.Audio;
using TSLib.Scheduler;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class PlayerAttachmentTests
	{
		private sealed class SilentEncoder : IOpusPacketStream
		{
			private int bitrate;
			public int Disposals { get; private set; }
			public int Bitrate
			{
				get => bitrate;
				set
				{
					if (Disposals != 0) throw new ObjectDisposedException(nameof(SilentEncoder));
					bitrate = value;
				}
			}
			public int Push(ReadOnlySpan<byte> input, Span<byte> output, out int consumed)
			{
				consumed = input.Length;
				return 0;
			}
			public void Dispose() => Disposals++;
		}

		private sealed class Source : IPlayerSource
		{
			public event EventHandler? OnSongEnd;
			public event EventHandler<SongInfoChanged>? OnSongUpdated;
			public EventHandler CaptureEnd() => OnSongEnd ?? throw new InvalidOperationException("Not attached");
			public EventHandler<SongInfoChanged> CaptureUpdate() => OnSongUpdated ?? throw new InvalidOperationException("Not attached");
			public int Disposals { get; private set; }
			public TimeSpan? Position => null;
			public TimeSpan? Length => null;
			public Task Seek(TimeSpan position) => Task.CompletedTask;
			public int Read(byte[] buffer, int offset, int length, out Meta? meta)
			{
				meta = null;
				return 0;
			}
			public void Dispose() => Disposals++;
		}

		[Test]
		public async Task RetiredPlayerDoesNotReceiveCapturedOrFutureBitrateChanges()
		{
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(12));
			using var scheduler = new DedicatedTaskScheduler(default);
			using var entered = new ManualResetEventSlim();
			using var release = new ManualResetEventSlim();
			var root = new ConfRoot();
			var bitrate = root.Bot.Audio.Bitrate;
			var oldEncoder = new SilentEncoder();
			var newEncoder = new SilentEncoder();
			Player? old = null, replacement = null;
			Task? publish = null;
			EventHandler<ConfigChangedEventArgs<int>> blocker = (_, e) =>
			{
				if (e.NewValue != 72) return;
				entered.Set();
				if (!release.Wait(TimeSpan.FromSeconds(5))) throw new TimeoutException("fixture callback gate");
			};
			// Hold the already captured invocation list before the
			// player's handler executes.
			bitrate.Changed += blocker;
			try
			{
				await scheduler.Invoke(() =>
				{
					old = new Player(root, root.Bot, scheduler, default,
						(codec, initial) => new EncoderPipe(codec, oldEncoder) { Bitrate = initial });
					bitrate.Value = 64;
					Assert.AreEqual(64000, oldEncoder.Bitrate);
				}).WaitAsync(timeout.Token);

				publish = Task.Run(() => bitrate.Value = 72);
				Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(3)));
				await scheduler.Invoke(() =>
				{
					old!.Dispose();
					old.Dispose();
					Assert.AreEqual(1, oldEncoder.Disposals);
					replacement = new Player(root, root.Bot, scheduler, default,
						(codec, initial) => new EncoderPipe(codec, newEncoder) { Bitrate = initial });
					Assert.AreEqual(72000, newEncoder.Bitrate);
				}).WaitAsync(timeout.Token);
				release.Set();
				await publish.WaitAsync(timeout.Token);

				await scheduler.Invoke(() =>
				{
					bitrate.Value = 80;
					Assert.AreEqual(80000, newEncoder.Bitrate);
					Assert.AreEqual(64000, oldEncoder.Bitrate);
					Assert.AreEqual(1, oldEncoder.Disposals);
					Assert.AreEqual(0, newEncoder.Disposals);
					replacement!.Dispose();
					bitrate.Value = 96;
					Assert.AreEqual(80000, newEncoder.Bitrate);
					Assert.AreEqual(1, newEncoder.Disposals);
				}).WaitAsync(timeout.Token);
			}
			finally
			{
				release.Set();
				bitrate.Changed -= blocker;
				try { if (publish != null) await publish.WaitAsync(TimeSpan.FromSeconds(3)); }
				finally
				{
					await scheduler.Invoke(() => { old?.Dispose(); replacement?.Dispose(); })
						.WaitAsync(TimeSpan.FromSeconds(3));
				}
			}
		}

		[TestCase(false)]
		[TestCase(true)]
		public async Task ReattachmentRejectsOldQueuedAndCapturedEvents(bool sameSource)
		{
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			using var scheduler = new DedicatedTaskScheduler(default);
			var old = new Source();
			var replacement = sameSource ? old : new Source();
			Player? player = null;
			EventArgs? acceptedEnd = null;
			int endings = 0, updates = 0;
			try
			{
				await scheduler.Invoke(() =>
				{
					var root = new ConfRoot();
					player = new Player(root, root.Bot, scheduler, default,
						(codec, bitrate) => new EncoderPipe(codec, new SilentEncoder { Bitrate = bitrate }));
					player.OnSongEnd += (_, e) => { endings++; acceptedEnd = e; return Task.CompletedTask; };
					player.OnSongUpdated += (_, e) => { updates++; return Task.CompletedTask; };
					player.Play(old);
					var previousAttachment = player.SourceAttachment;
					var oldEnd = old.CaptureEnd();
					var oldUpdate = old.CaptureUpdate();
					// Queue delivery from a different thread while this owner
					// task is still running, then replace before dispatch.
					Assert.IsTrue(Task.Run(() =>
					{
						oldEnd(old, EventArgs.Empty);
						oldUpdate(old, new SongInfoChanged { Title = "old queued" });
					}).Wait(TimeSpan.FromSeconds(3)));
					player.Play(replacement);
					Assert.AreNotSame(previousAttachment, player.SourceAttachment);
					Assert.AreEqual(sameSource ? 0 : 1, old.Disposals);
					// A producer may already hold a previous delegate snapshot
					// despite unsubscription. It must not impersonate the new attachment.
					oldEnd(old, EventArgs.Empty);
					oldUpdate(old, new SongInfoChanged { Title = "old captured" });
					Assert.AreEqual(0, endings);
					Assert.AreEqual(0, updates);
				}).WaitAsync(timeout.Token);
				await scheduler.Invoke(() =>
				{
					// Previously queued callbacks ran before this owner task.
					Assert.AreEqual(0, endings);
					Assert.AreEqual(0, updates);
					replacement.CaptureEnd()(replacement, EventArgs.Empty);
					replacement.CaptureUpdate()(replacement, new SongInfoChanged { Title = "current" });
					Assert.AreEqual(1, endings);
					Assert.AreEqual(1, updates);
					Assert.IsTrue(player!.IsCurrentEndEvent(acceptedEnd!));
					var stopEnd = replacement.CaptureEnd();
					var stopUpdate = replacement.CaptureUpdate();
					player.Stop();
					Assert.IsFalse(player.IsCurrentEndEvent(acceptedEnd!));
					stopEnd(replacement, EventArgs.Empty);
					stopUpdate(replacement, new SongInfoChanged { Title = "stopped" });
					Assert.AreEqual(1, endings);
					Assert.AreEqual(1, updates);
					Assert.AreEqual(1, replacement.Disposals);
					Assert.IsNull(player.CurrentPlayerSource);
					Assert.Throws<AudioBotException>(() => player.Seek(TimeSpan.Zero));
					Assert.AreEqual(0, player.MergePipe.Count);
				}).WaitAsync(timeout.Token);
			}
			finally
			{
				if (player != null)
					await scheduler.Invoke(() => player.Dispose()).WaitAsync(TimeSpan.FromSeconds(3));
			}
		}
	}
}
