// Licensed under OSL-3.0. Linux kernel confinement and descriptor handoff.
#pragma once
#include "mssv/native_ytdl_sandbox_policy.h"
#include "mssv/native_ffmpeg_process.h"
#include <sys/types.h>

namespace mssv::ytdl_sandbox_detail {
using Fd=audio::FfmpegDescriptor;
struct Rule {Fd fd;std::uint64_t access;};
using Clock=std::chrono::steady_clock;

std::optional<std::vector<Rule>> runtime_rules(const Plan& plan);
bool isolate_namespaces() noexcept;
bool mount_private_proc() noexcept;
std::optional<Rule> private_cookie_copy(Fd source);
std::optional<Rule> private_cookie_jar(std::string_view content);
bool restrict_extractor(std::span<const Rule> rules,bool writable_cookie=false);
Fd loopback_listener(std::uint16_t& port) noexcept;
bool send_listener(int channel,int listener) noexcept;
Fd receive_listener(int channel,Clock::time_point deadline) noexcept;
int serve_connect_proxy(int listener,const Pins& pins,pid_t child,Clock::time_point deadline,int diagnostics=-1,
    std::uint16_t upstream_proxy_port=0) noexcept;
bool close_extra_descriptors() noexcept;
}
