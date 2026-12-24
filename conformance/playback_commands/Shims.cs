// Licensed under the Open Software License v. 3.0.
// Package-free seams for the linked Player, PlayManager, FFmpeg producer,
// actual dedicated scheduler, merge/chain pipes, clock and event types.
// No production config, real network, child process, timed audio thread or codec.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using TS3AudioBot.Audio;
using TS3AudioBot.ResourceFactories;
using TSLib.Audio;

namespace NLog {
    internal sealed class Logger {
        internal void Trace(params object?[] values) { }
        internal void ConditionalTrace(params object?[] values) { }
        internal void Debug(params object?[] values) { }
        internal void Info(params object?[] values) { }
        internal void Warn(params object?[] values) { }
        internal void Error(params object?[] values) { }
    }
    internal static class LogManager { internal static Logger GetCurrentClassLogger()=>new Logger(); }
}
namespace TSLib {
    public enum Codec { OpusMusic }
    public readonly struct Uid {
        public static Uid Anonymous=>default;
        public static bool operator ==(Uid a,Uid b)=>true;
        public static bool operator !=(Uid a,Uid b)=>false;
        public override bool Equals(object? other)=>other is Uid;
        public override int GetHashCode()=>0;
    }
}
namespace TSLib.Helper {
    public readonly struct Id {
        public static Id Null=>default;
        public static bool operator ==(Id a,Id b)=>true;
        public static bool operator !=(Id a,Id b)=>false;
        public override bool Equals(object? other)=>other is Id;
        public override int GetHashCode()=>0;
        public override string ToString()=>"fixture";
    }
    internal static class Tools {
        internal static readonly Encoding Utf8Encoder=Encoding.UTF8;
        internal static void SetLogId(string value) { }
        internal static void SetLogId(Id value) { }
        internal static int Clamp(int x,int a,int b)=>Math.Min(Math.Max(x,a),b);
        internal static float Clamp(float x,float a,float b)=>Math.Min(Math.Max(x,a),b);
        internal static TimeSpan Max(this TimeSpan a,TimeSpan b)=>a>b?a:b;
    }
}
namespace TS3AudioBot.Config {
    public sealed class Change<T> : EventArgs { public T NewValue { get; set; }=default!; }
    public sealed class ConfigValue<T> {
        public T Value { get; set; }=default!;
        public event EventHandler<Change<T>>? Changed;
        public static implicit operator T(ConfigValue<T> value)=>value.Value;
    }
    public sealed class ConfToolsFfmpeg { public ConfigValue<string> Path { get; }=new ConfigValue<string>{Value="fixture"}; }
    public sealed class ConfTools { public ConfToolsFfmpeg Ffmpeg { get; }=new ConfToolsFfmpeg(); }
    public sealed class ConfRoot { public ConfTools Tools { get; }=new ConfTools(); }
    public sealed class ConfVolume { public float Default { get; }=1;public float Min { get; }=0;public float Max { get; }=2; }
    public sealed class ConfAudio { public ConfVolume Volume { get; }=new ConfVolume();public ConfigValue<int> Bitrate { get; }=new ConfigValue<int>{Value=32}; }
    public sealed class ConfBot { public ConfAudio Audio { get; }=new ConfAudio(); }
}
namespace TS3AudioBot.Helper {
    internal static class Util { internal const RegexOptions DefaultRegexConfig=RegexOptions.Compiled|RegexOptions.IgnoreCase|RegexOptions.ECMAScript; }
    internal static class AttributeStrings { internal const string UnderDevelopment="fixture"; }
    internal static class TextUtil { internal static TimeSpan ParseTime(string value)=>TimeSpan.Parse(value); }
    internal static class WebWrapper {
        internal static Func<Task<HttpResponseMessage>> Respond=()=>throw new InvalidOperationException("Unexpected HTTP");
        internal static HttpRequestMessage Request(string url)=>new HttpRequestMessage(HttpMethod.Get,url);
        internal static HttpRequestMessage WithHeader(this HttpRequestMessage req,string name,string value) { req.Headers.Add(name,value);return req; }
        internal static async Task<HttpResponseMessage> UnsafeResponse(this HttpRequestMessage req) { using(req) return await Respond(); }
        internal static string? GetSingle(this HttpHeaders headers,string name)
            => headers.TryGetValues(name,out var values)?values.FirstOrDefault():null;
    }
}
namespace TS3AudioBot.Localization {
    internal static class strings {
        internal const string error_playmgr_internal_error="audio error",error_playlist_is_empty="empty playlist",
            info_playmgr_no_next_song="no next",info_playmgr_no_previous_song="no previous",error_playmgr_many_songs_failed="failed {0}";
    }
}
namespace TS3AudioBot.Environment {
    public sealed class Stats { public void TrackSongLoad(string? type,bool success,bool manual) { } }
}
namespace TS3AudioBot.CommandSystem.CommandResults { public interface IAudioResourceResult { AudioResource AudioResource { get; } } }
namespace TS3AudioBot.ResourceFactories {
    public sealed class AudioResource {
        public string AudioType=>"fixture";
        public string ResourceId { get; }
        public string? ResourceTitle { get; set; }
        public AudioResource(string id) { ResourceId=id;ResourceTitle=id; }
    }
    public class PlayResource : IMetaContainer {
        public string PlayUri { get; }
        public AudioResource AudioResource { get; }
        public PlayInfo? PlayInfo { get; set; }
        public PlayResource(string url,AudioResource resource) { PlayUri=url;AudioResource=resource; }
    }
    public sealed class MediaPlayResource : PlayResource {
        public bool IsIcyStream { get; }=true;
        public MediaPlayResource(string url,AudioResource resource):base(url,resource) { }
    }
    public sealed class ResolveContext {
        public Func<string,Task<PlayResource>> Resolve=key=>throw new InvalidOperationException("Unexpected resolution "+key);
        public Task<PlayResource> Load(string link,string? type)=>Resolve(link);
        public Task<PlayResource> Load(AudioResource ar)=>Resolve(ar.ResourceId);
        public string RestoreLink(AudioResource ar)=>ar.ResourceId;
    }
}
namespace TS3AudioBot.Playlists {
    public sealed class FixtureList { public List<PlaylistItem> Items { get; }=new List<PlaylistItem>(); }
    public sealed class PlaylistManager {
        public FixtureList CurrentList { get; }=new FixtureList();
        public int Index { get; set; }
        public PlaylistItem? Current=>Index>=0&&Index<CurrentList.Items.Count?CurrentList.Items[Index]:null;
        public void Clear()=>CurrentList.Items.Clear();
        public void Queue(PlaylistItem item)=>CurrentList.Items.Add(item);
        public void Queue(IEnumerable<PlaylistItem> items)=>CurrentList.Items.AddRange(items);
        public PlaylistItem? Next(bool manual) { Index++;return Current; }
        public PlaylistItem? Previous(bool manual) { Index--;return Current; }
    }
}
namespace TSLib.Audio {
    public sealed class Meta { }
    public class FixturePipe : IAudioPipe {
        public IAudioPassiveConsumer? OutStream { get; set; }
        public bool Active=>true;
        public void Write(Span<byte> data,Meta? meta) { }
    }
    public sealed class CheckActivePipe : FixturePipe { }
    public sealed class VolumePipe : FixturePipe { public float Volume { get; set; } }
    public sealed class EncoderPipe : FixturePipe,ISampleInfo,IDisposable {
        public int PacketSize=>3840;
        public int Bitrate { get; set; }
        public int SampleRate=>48000;
        public int Channels=>2;
        public int BitsPerSample=>16;
        public void Dispose() { }
    }
    // No audio worker: the harness drives reads on its caller thread.
    public sealed class PreciseTimedPipe : IAudioActiveProducer,IAudioActiveConsumer,IDisposable {
        public PreciseAudioTimer AudioTimer { get; }
        public bool Paused { get; set; }=true;
        public int ReadBufferSize { get; set; }
        public IAudioPassiveProducer? InStream { get; set; }
        public IAudioPassiveConsumer? OutStream { get; set; }
        public PreciseTimedPipe(ISampleInfo info,TSLib.Helper.Id id) { AudioTimer=new PreciseAudioTimer(info); }
        public void Dispose() { }
    }
}
namespace TS3AudioBot.Audio {
    public sealed class StallCheckPipe : TSLib.Audio.FixturePipe { public void SetStall() { } }
    internal static class AudioValues {
        internal static float FactorToHumanVolume(float v)=>v;
        internal static float HumanVolumeToFactor(float v)=>v;
    }
    internal static class NativePcmMix { internal static PassiveMergePipe CreatePipe()=>new PassiveMergePipe(); }
    internal static class NativePcmGain { internal static VolumePipe CreatePipe()=>new VolumePipe(); }
    internal static class NativeOpusEncoder { internal static EncoderPipe CreatePipe(TSLib.Codec codec,int bitrate)=>new EncoderPipe{Bitrate=bitrate}; }
    internal interface IFfmpegProcess : IDisposable {
        bool HasExited { get; }
        Stream Input { get; }
        Stream Output { get; }
        void Start(string executable,IReadOnlyList<string> arguments,Action<string> onErrorLine);
        void BeginErrorRead();
    }
    internal static class FfmpegProcessFactory {
        internal static Func<IFfmpegProcess> Create=()=>throw new InvalidOperationException("Fixture process required");
        internal static IFfmpegProcess CreateConfigured()=>Create();
    }
}
