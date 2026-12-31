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
			public int Bitrate { get; set; }
			public int Push(ReadOnlySpan<byte> input, Span<byte> output, out int consumed)
			{
				consumed = input.Length;
				return 0;
			}
			public void Dispose() { }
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
