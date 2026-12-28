// Licensed under the Open Software License v. 3.0.
// Package-free deterministic fixture seams only, never included in the bot.
// No external HTTP, real child processes, real scheduler or production config.
using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;

namespace NLog {
    internal sealed class Logger {
        internal void Trace(params object?[] values) { }
        internal void Debug(params object?[] values) { }
        internal void Info(params object?[] values) { }
        internal void Warn(params object?[] values) { }
        internal void Error(params object?[] values) { }
    }
    internal static class LogManager { internal static Logger GetCurrentClassLogger()=>new Logger(); }
}
namespace TSLib.Audio { public sealed class Meta { } }
namespace TSLib.Helper {
    public readonly struct Id { public override string ToString()=>"fixture"; }
    internal static class Tools {
        internal static readonly Encoding Utf8Encoder=Encoding.UTF8;
        internal static void SetLogId(string value) { }
    }
}
namespace TSLib.Scheduler {
    public sealed class DedicatedTaskScheduler : TaskScheduler {
        protected override IEnumerable<Task>? GetScheduledTasks()=>Array.Empty<Task>();
        protected override void QueueTask(Task task)=>throw new NotSupportedException();
        protected override bool TryExecuteTaskInline(Task task,bool queued)=>false;
    }
}
namespace TS3AudioBot.Config {
    public sealed class ConfigValue<T> { public T Value { get; set; }=default!; }
    public sealed class ConfToolsFfmpeg { public ConfigValue<string> Path { get; }=new ConfigValue<string>{Value="fixture"}; }
}
namespace TS3AudioBot.Helper {
    internal static class Util {
        internal const RegexOptions DefaultRegexConfig=RegexOptions.Compiled|RegexOptions.IgnoreCase|RegexOptions.ECMAScript;
    }
    internal static class WebWrapper {
        internal static Func<Task<HttpResponseMessage>> Respond=()=>throw new InvalidOperationException("Unexpected HTTP");
        internal static HttpRequestMessage Request(string url)=>new HttpRequestMessage(HttpMethod.Get,url);
        internal static HttpRequestMessage WithHeader(this HttpRequestMessage req,string name,string value) {
            req.Headers.Add(name,value);return req;
        }
        internal static async Task<HttpResponseMessage> UnsafeResponse(this HttpRequestMessage req) {
            using(req) return await Respond();
        }
        internal static string? GetSingle(this HttpHeaders headers,string name)
            => headers.TryGetValues(name,out var values)?System.Linq.Enumerable.FirstOrDefault(values):null;
    }
}
namespace TS3AudioBot.Audio {
    // Exact interface shape; factory is deliberately unavailable in this fixture.
    internal interface IFfmpegProcess : IDisposable {
        bool HasExited { get; }
        Stream Input { get; }
        Stream Output { get; }
        void Start(string executable,IReadOnlyList<string> arguments,Action<string> onErrorLine);
        void BeginErrorRead();
    }
    internal static class FfmpegProcessFactory {
        internal static IFfmpegProcess CreateConfigured()=>throw new InvalidOperationException("Fixture process required");
    }
}
