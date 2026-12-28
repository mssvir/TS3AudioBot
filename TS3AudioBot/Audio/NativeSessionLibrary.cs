// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Licensed under the Open Software License v. 3.0.

using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using Microsoft.Win32.SafeHandles;

namespace TS3AudioBot.Audio
{
	// Explicit validation and service loader. The launcher must supply a
	// trusted immutable image, dependencies and independent digest. This is
	// not a sandbox for untrusted ELF code.
	internal static class NativeSessionLibrary
	{
		internal const string ImportName = "mssv_pinned_process_session_v1";
		internal const string PathVariable = "MSSV_TEST_NATIVE_LIBRARY";
		internal const string DigestVariable = "MSSV_TEST_NATIVE_SHA256";
		internal const string ServicePathVariable = "MSSV_NATIVE_SESSION_LIBRARY";
		internal const string ServiceDigestVariable = "MSSV_NATIVE_SESSION_SHA256";
		private const long MaxImageBytes = 64 * 1024 * 1024;
		private static readonly Lazy<LoadedImage> ValidationImage = new Lazy<LoadedImage>(() => Load(false));
		private static readonly Lazy<LoadedImage> ServiceImage = new Lazy<LoadedImage>(() => Load(true));
		private static readonly Lazy<LoadedImage> Image = new Lazy<LoadedImage>(() => (IsServiceRequested ? ServiceImage : ValidationImage).Value);

		// Keep both the library and its descriptor alive for the process
		// lifetime, including SafeHandle finalizers and cached P/Invoke stubs.
		private sealed class LoadedImage
		{
			internal readonly FileStream File;
			internal readonly IntPtr Handle;

			internal LoadedImage(FileStream file, IntPtr handle)
			{
				File = file;
				Handle = handle;
			}
		}

		internal static IntPtr GetHandle() => Image.Value.Handle;

		private static bool IsServiceRequested => FfmpegProcessFactory.ConfiguredMode == FfmpegProcessMode.NativeCanary || NativePcmGain.IsNativeRequested || NativeOpusEncoder.IsNativeRequested || NativePcmMix.IsNativeRequested;

		// Receive-only consumers must explicitly select the independently pinned
		// service image, even when every playback backend remains managed.
		internal static IntPtr GetReceiveHandle(bool service) => (service ? ServiceImage : ValidationImage).Value.Handle;

		private static LoadedImage Load(bool service)
		{
			var file = OpenVerified(
				System.Environment.GetEnvironmentVariable(service ? ServicePathVariable : PathVariable),
				System.Environment.GetEnvironmentVariable(service ? ServiceDigestVariable : DigestVariable),
				requireServiceImage: service);
			IntPtr handle = IntPtr.Zero;
			try
			{
				// Loading by the held fd avoids reopening a replaced pathname.
				// It does not prevent in-place modification of a writable inode.
				string fdPath = "/proc/self/fd/" + file.SafeFileHandle.DangerousGetHandle().ToInt64();
				handle = NativeLibrary.Load(fdPath);
				foreach (string name in new[] {
					"mssv_session_abi_version", "mssv_session_configure_limit", "mssv_session_open",
					"mssv_session_take_stdin", "mssv_session_take_stdout",
					"mssv_session_poll_exit", "mssv_session_duration_ms",
					"mssv_session_stop", "mssv_session_destroy" })
					NativeLibrary.GetExport(handle, name);
				return new LoadedImage(file, handle);
			}
			catch
			{
				try { if (handle != IntPtr.Zero) NativeLibrary.Free(handle); }
				finally { file.Dispose(); }
				throw;
			}
		}

		internal static FileStream OpenVerified(string? path, string? expectedSha256, bool requireServiceImage = false)
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
				(RuntimeInformation.ProcessArchitecture != Architecture.X64 &&
				 RuntimeInformation.ProcessArchitecture != Architecture.Arm64))
				throw new PlatformNotSupportedException("Pinned native sessions require Linux x64 or arm64");
			if (requireServiceImage && GetEffectiveUid() == 0)
				throw new IOException("Native service requires an unprivileged process");

			if (string.IsNullOrEmpty(path) || path[0] != '/' || path.IndexOf('\0') >= 0 ||
				!string.Equals(Path.GetFullPath(path), path, StringComparison.Ordinal))
				throw new ArgumentException("An explicit normalized absolute native library path is required", nameof(path));
			if (expectedSha256 == null || expectedSha256.Length != 64)
				throw new ArgumentException("An independently pinned SHA-256 digest is required", nameof(expectedSha256));
			byte[] expected;
			try { expected = Convert.FromHexString(expectedSha256); }
			catch (FormatException)
			{
				throw new ArgumentException("Invalid SHA-256 digest", nameof(expectedSha256));
			}

			// Refuse a final-component symlink; nonblocking open prevents
			// a FIFO from hanging validation before its type is checked.
			int nofollow = RuntimeInformation.ProcessArchitecture == Architecture.Arm64
				? OpenNofollowArm64 : OpenNofollowX64;
			int fd = OpenFile(path, OpenCloexec | nofollow | OpenNonblock | OpenNoctty);
			if (fd < 0)
				throw new Win32Exception(Marshal.GetLastWin32Error(), "Cannot open pinned native library");
			if (fd == 0)
			{
				// SafeFileHandle treats zero as invalid on some runtimes.
				CloseFile(fd);
				throw new IOException("Unexpected native library file descriptor");
			}
			var owner = new SafeFileHandle(new IntPtr(fd), true);
			FileStream? file = null;
			try
			{
				var before = CheckFile(fd, requireServiceImage);
				file = new FileStream(owner, FileAccess.Read, 65536, false);
				using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
				var buffer = new byte[65536];
				long total = 0;
				int count;
				while ((count = file.Read(buffer, 0, buffer.Length)) != 0)
				{
					total += count;
					if (total > MaxImageBytes || (ulong)total > before.Size)
						throw new IOException("Native library size changed during verification");
					hash.AppendData(buffer, 0, count);
				}
				var after = CheckFile(fd, requireServiceImage);
				if ((ulong)total != before.Size || before.Size != after.Size ||
					before.Mode != after.Mode || before.Uid != after.Uid ||
					before.ChangeSeconds != after.ChangeSeconds ||
					before.ChangeNanoseconds != after.ChangeNanoseconds ||
					before.ModifySeconds != after.ModifySeconds ||
					before.ModifyNanoseconds != after.ModifyNanoseconds)
					throw new IOException("Native library changed during verification");
				if (!CryptographicOperations.FixedTimeEquals(hash.GetHashAndReset(), expected))
					throw new InvalidDataException("Native library SHA-256 does not match the pinned digest");
				file.Position = 0;
				return file;
			}
			catch
			{
				if (file != null) file.Dispose();
				else owner.Dispose();
				throw;
			}
		}

		private static Statx CheckFile(int fd, bool requireServiceImage)
		{
			const uint required = 0x0001 | 0x0002 | 0x0008 | 0x0040 | 0x0080 | 0x0200;
			if (StatFile(fd, "", 0x1000, required, out var data) != 0)
				throw new Win32Exception(Marshal.GetLastWin32Error(), "Cannot inspect pinned native library");
			if ((data.Mask & required) != required ||
				(data.Mode & 0xF000) != 0x8000 || (data.Mode & 0x0012) != 0 ||
				(data.Uid != 0 && (requireServiceImage || data.Uid != GetEffectiveUid())) ||
				data.Size == 0 || data.Size > MaxImageBytes)
				throw new IOException("Native library must be a bounded regular file owned by root or the runner, without group/other write permission");
			return data;
		}

		// Linux UAPI statx is fixed-width; unlike struct stat, the layout is
		// stable across the two supported 64-bit Linux architectures.
		[StructLayout(LayoutKind.Explicit, Size = 256)]
		private struct Statx
		{
			[FieldOffset(0)] public uint Mask;
			[FieldOffset(20)] public uint Uid;
			[FieldOffset(28)] public ushort Mode;
			[FieldOffset(40)] public ulong Size;
			[FieldOffset(96)] public long ChangeSeconds;
			[FieldOffset(104)] public uint ChangeNanoseconds;
			[FieldOffset(112)] public long ModifySeconds;
			[FieldOffset(120)] public uint ModifyNanoseconds;
		}

		private const int OpenCloexec = 0x80000;
		// arm64 retains the AArch32-compatible O_NOFOLLOW value.
		private const int OpenNofollowX64 = 0x20000;
		private const int OpenNofollowArm64 = 0x8000;
		private const int OpenNoctty = 0x100;
		private const int OpenNonblock = 0x800;

		[DllImport("libc", EntryPoint = "open", SetLastError = true)]
		private static extern int OpenFile([MarshalAs(UnmanagedType.LPUTF8Str)] string path, int flags);
		[DllImport("libc", EntryPoint = "close")]
		private static extern int CloseFile(int fd);
		[DllImport("libc", EntryPoint = "statx", SetLastError = true)]
		private static extern int StatFile(int dirfd, [MarshalAs(UnmanagedType.LPUTF8Str)] string path,
			int flags, uint mask, out Statx data);
		[DllImport("libc", EntryPoint = "geteuid")]
		private static extern uint GetEffectiveUid();
	}
}
