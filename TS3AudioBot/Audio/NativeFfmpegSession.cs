// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Licensed under the Open Software License v. 3.0.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace TS3AudioBot.Audio
{
	// Native session interop requires a pinned library image. The service
	// selection and preflight are explicit and fail closed.
	internal sealed class NativeFfmpegSession : IDisposable
	{
		private const int MaxArguments = 256;
		private const int MaxArgumentBytes = 64 * 1024;
		private readonly object sync = new object();
		private readonly SessionHandle handle;

		private NativeFfmpegSession(SessionHandle handle) => this.handle = handle;

		internal static void Preflight()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
				throw new PlatformNotSupportedException("Native FFmpeg sessions require Linux");
			NativeMethods.EnsureLoaded();
			if (NativeMethods.Version() != 1)
				throw new NotSupportedException("Unsupported native FFmpeg session ABI");
		}

		// Called once by the service preflight, before admitting any sessions.
		internal static void ConfigureServiceLimit(uint limit)
		{
			int error = NativeMethods.ConfigureLimit(limit);
			if (error != 0)
				throw new Win32Exception(error, "Native FFmpeg session limit rejected");
		}

		public static NativeFfmpegSession Open(string executable, IReadOnlyList<string> arguments)
		{
			ValidateArguments(executable, arguments);
			Preflight();

			// Marshal argv directly, with no command-line or shell parser.
			var strings = new IntPtr[arguments.Count + 1];
			IntPtr vector = IntPtr.Zero;
			try
			{
				strings[0] = Marshal.StringToCoTaskMemUTF8(executable);
				if (arguments.Count != 0)
					vector = Marshal.AllocHGlobal(checked(arguments.Count * IntPtr.Size));
				for (int i = 0; i < arguments.Count; i++)
				{
					strings[i + 1] = Marshal.StringToCoTaskMemUTF8(arguments[i]);
					Marshal.WriteIntPtr(vector, i * IntPtr.Size, strings[i + 1]);
				}
				int status = NativeMethods.Open(strings[0], vector, (uint)arguments.Count,
					out var result, out var error, out var retryAfter);
				if (status != 0)
				{
					result?.Dispose();
					// Admission denial has no OS errno; never silently retry or fall back.
					if (status == 1)
						throw new InvalidOperationException($"Native FFmpeg admission denied; retry after {retryAfter} ms");
					throw new Win32Exception(error != 0 ? error : 5,
						$"Native FFmpeg start failed (status {status}, errno {error})");
				}
				if (result == null || result.IsInvalid)
				{
					result?.Dispose();
					throw new InvalidOperationException("Native FFmpeg returned an invalid session");
				}
				try { return new NativeFfmpegSession(result); }
				catch { result.Dispose(); throw; }
			}
			finally
			{
				if (vector != IntPtr.Zero)
					Marshal.FreeHGlobal(vector);
				foreach (var pointer in strings)
					if (pointer != IntPtr.Zero)
						Marshal.FreeCoTaskMem(pointer);
			}
		}

		internal static void ValidateArguments(string executable, IReadOnlyList<string> arguments)
		{
			if (string.IsNullOrEmpty(executable) || executable[0] != '/')
				throw new ArgumentException("Native executable must use an absolute Linux path", nameof(executable));
			if (arguments == null)
				throw new ArgumentNullException(nameof(arguments));
			if (arguments.Count > MaxArguments)
				throw new ArgumentException("Too many native FFmpeg arguments", nameof(arguments));
			int remaining = MaxArgumentBytes;
			Consume(executable, ref remaining);
			foreach (var argument in arguments)
				Consume(argument, ref remaining);
		}

		private static void Consume(string value, ref int remaining)
		{
			if (value == null || value.IndexOf('\0') >= 0)
				throw new ArgumentException("Native FFmpeg argument contains a null value");
			int bytes = Encoding.UTF8.GetByteCount(value);
			if (bytes >= remaining)
				throw new ArgumentException("Native FFmpeg arguments exceed the byte limit");
			remaining -= bytes + 1;
		}

		// The returned stream owns its transferred fd and may outlive this session.
		// Callers must coordinate blocking I/O with stopping and disposing the session.
		public Stream TakeInput() => TakeStream(true);
		public Stream TakeOutput() => TakeStream(false);

		private Stream TakeStream(bool input)
		{
			lock (sync)
			{
				EnsureOpen();
				int fd = input ? NativeMethods.TakeStdin(handle) : NativeMethods.TakeStdout(handle);
				if (fd < 0)
					throw new InvalidOperationException("Native FFmpeg stream is no longer available");
				var owner = new SafeFileHandle(new IntPtr(fd), true);
				try { return new FileStream(owner, input ? FileAccess.Write : FileAccess.Read, 4096, false); }
				catch { owner.Dispose(); throw; }
			}
		}

		public bool HasExited
		{
			get
			{
				lock (sync)
				{
					EnsureOpen();
					int state = NativeMethods.PollExit(handle);
					if (state < 0)
						throw new InvalidOperationException("Native FFmpeg exit observation failed");
					return state == 1;
				}
			}
		}

		public TimeSpan? Duration
		{
			get
			{
				lock (sync)
				{
					EnsureOpen();
					int state = NativeMethods.Duration(handle, out long milliseconds);
					if (state < 0)
						throw new InvalidOperationException("Native FFmpeg duration observation failed");
					return state == 1 ? TimeSpan.FromMilliseconds(milliseconds) : (TimeSpan?)null;
				}
			}
		}

		public void Stop(uint graceMs = 100, uint killMs = 1000)
		{
			lock (sync)
			{
				EnsureOpen();
				int error = NativeMethods.Stop(handle, graceMs, killMs);
				if (error != 0)
					throw new Win32Exception(error, "Native FFmpeg cleanup was not confirmed");
			}
		}

		private void EnsureOpen()
		{
			if (handle.IsClosed || handle.IsInvalid)
				throw new ObjectDisposedException(nameof(NativeFfmpegSession));
		}

		public void Dispose()
		{
			lock (sync)
				handle.Dispose();
		}

		private sealed class SessionHandle : SafeHandleZeroOrMinusOneIsInvalid
		{
			public SessionHandle() : base(true) { }
			protected override bool ReleaseHandle()
			{
				NativeMethods.Destroy(handle);
				return true;
			}
		}

		private static class NativeMethods
		{
			private const string Library = NativeSessionLibrary.ImportName;

			static NativeMethods()
			{
				// Use a private import name; never fall back to a search-path
				// copy of libmssv_process_session.so.1. Other imports keep
				// their ordinary resolution behavior.
				NativeLibrary.SetDllImportResolver(typeof(NativeFfmpegSession).Assembly,
					(name, _, __) => name == Library ? NativeSessionLibrary.GetHandle() : IntPtr.Zero);
			}

			internal static void EnsureLoaded() => NativeSessionLibrary.GetHandle();

			[DllImport(Library, EntryPoint = "mssv_session_abi_version", CallingConvention = CallingConvention.Cdecl)]
			internal static extern uint Version();
			[DllImport(Library, EntryPoint = "mssv_session_configure_limit", CallingConvention = CallingConvention.Cdecl)]
			internal static extern int ConfigureLimit(uint limit);
			[DllImport(Library, EntryPoint = "mssv_session_open", CallingConvention = CallingConvention.Cdecl)]
			internal static extern int Open(IntPtr executable, IntPtr arguments, uint count,
				out SessionHandle session, out int nativeError, out uint retryAfterMs);
			[DllImport(Library, EntryPoint = "mssv_session_take_stdin", CallingConvention = CallingConvention.Cdecl)]
			internal static extern int TakeStdin(SessionHandle session);
			[DllImport(Library, EntryPoint = "mssv_session_take_stdout", CallingConvention = CallingConvention.Cdecl)]
			internal static extern int TakeStdout(SessionHandle session);
			[DllImport(Library, EntryPoint = "mssv_session_poll_exit", CallingConvention = CallingConvention.Cdecl)]
			internal static extern int PollExit(SessionHandle session);
			[DllImport(Library, EntryPoint = "mssv_session_duration_ms", CallingConvention = CallingConvention.Cdecl)]
			internal static extern int Duration(SessionHandle session, out long milliseconds);
			[DllImport(Library, EntryPoint = "mssv_session_stop", CallingConvention = CallingConvention.Cdecl)]
			internal static extern int Stop(SessionHandle session, uint graceMs, uint killMs);
			[DllImport(Library, EntryPoint = "mssv_session_destroy", CallingConvention = CallingConvention.Cdecl)]
			internal static extern void Destroy(IntPtr session);
		}
	}
}
