// Licensed under the Open Software License v. 3.0.
using System;
using TSLib.Audio;

// The original interface file references metadata, unused by this fixture.
namespace TSLib.Audio { public sealed class Meta {} }

internal static class Program
{
    private static void Trace(PreciseAudioTimer timer) =>
        Console.WriteLine(timer.SongPosition.Ticks * 100);
    private static void Exercise(int channels)
    {
        var timer = new PreciseAudioTimer(48000, 16, channels);
        int packet = 960 * 2 * channels;
        timer.SongPositionOffset = TimeSpan.FromMilliseconds(123);
        timer.Start();
        Trace(timer);
        timer.PushBytes(packet);
        Trace(timer);
        timer.PushBytes(packet);
        Trace(timer);
        timer.ResetRemoteBuffer();
        Trace(timer);
        timer.PushBytes(packet);
        Trace(timer);
        timer.Stop();
        Trace(timer);
        timer.SongPositionOffset = timer.SongPosition;
        timer.Start();
        Trace(timer);
        timer.PushBytes(packet);
        Trace(timer);
        timer.Reset();
        Trace(timer);
        timer.SongPositionOffset = TimeSpan.FromMilliseconds(5000);
        timer.Start();
        timer.PushBytes(packet);
        Trace(timer);
    }
    private static void Main()
    {
        // Position only: no wall-clock comparison, timed pipe or live UDP.
        Exercise(1);
        Exercise(2);
    }
}
