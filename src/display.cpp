#include <winsock2.h>
#include <afunix.h>
#include "display.h"
#include "display_query.h"
#include <atomic>
#include <bit>
#include <cstring>

namespace display {
namespace {
std::atomic<HWND> watched{};
std::atomic<uint64_t> nextPoll{}, result{}; // generation in upper bits, answer + 1 in low two
std::atomic<bool> pending{};

template <class T> T wineFunction(const char *name) {
    return std::bit_cast<T>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name));
}

std::string environment(const char *key) {
    char buf[512]{};
    const auto n = GetEnvironmentVariableA(key,buf,sizeof buf);
    if (n && n < sizeof buf) return std::string(buf,n);
    // Proton can omit XDG_RUNTIME_DIR from the Win32 environment.
    const auto get = wineFunction<LONG (WINAPI *)(const char *,char *,unsigned)>("__wine_get_unix_env");
    if (get && get(key,buf,sizeof buf)==0) return buf;
    return {};
}

int unixPid() {
    // Proton's ProcessWineUnixPid returns the compositor-visible PID.
    // GetCurrentProcessId() is a separate wineserver identifier.
    const auto query = wineFunction<LONG (WINAPI *)(HANDLE,ULONG,void*,ULONG,ULONG*)>("NtQueryInformationProcess");
    int pid = -1;
    return query && query(GetCurrentProcess(),1101,&pid,sizeof pid,nullptr)==0 ? pid : -1;
}

struct Socket {
    SOCKET fd = socket(AF_UNIX,SOCK_STREAM,0);
    ~Socket() {
        if (fd!=INVALID_SOCKET) closesocket(fd);
    }
};

// Only the two local, read-only queries below. Bound both the reply size
// and the whole exchange, even if the compositor stalls mid-reply.
std::string request(sockaddr_un &address, std::string_view command) {
    Socket s;
    u_long nonblocking = 1;
    if (s.fd==INVALID_SOCKET || ioctlsocket(s.fd,FIONBIO,&nonblocking)) return {};
    const auto until = GetTickCount64()+200;
    auto ready = [&](short events) {
        WSAPOLLFD f{s.fd,events,0};
        const auto now = GetTickCount64();
        return now < until && WSAPoll(&f,1,int(until-now))==1;
    };
    if (connect(s.fd,reinterpret_cast<sockaddr*>(&address),sizeof address)) {
        if (WSAGetLastError()!=WSAEWOULDBLOCK || !ready(POLLWRNORM)) return {};
    }
    if (send(s.fd,command.data(),int(command.size()),0)!=int(command.size())) return {};
    std::string reply;
    char buffer[8192];
    while (reply.size()<1024*1024 && ready(POLLRDNORM)) {
        const int n=recv(s.fd,buffer,sizeof buffer,0);
        if (!n) return reply;
        if (n<0) return {};
        reply.append(buffer,n);
    }
    return {};
}

int detect(HWND hwnd) {
    DWORD owner{};
    RECT size{};
    if (!hwnd || !GetWindowThreadProcessId(hwnd,&owner) || owner!=GetCurrentProcessId() ||
        !GetClientRect(hwnd,&size) || size.right<=0 || size.bottom<=0) return -1;
    const auto dir = environment("XDG_RUNTIME_DIR");
    const auto instance = environment("HYPRLAND_INSTANCE_SIGNATURE");
    if (!dir.starts_with('/') || instance.empty() || instance.find_first_of("/\\:") != std::string::npos ||
        instance=="." || instance=="..") return -1;
    const int pid = unixPid();
    if (pid<=0) return -1;
    auto path = "Z:"+dir+"/hypr/"+instance+"/.socket.sock";
    sockaddr_un address{};
    if (path.size()>=sizeof address.sun_path) return -1;
    std::replace(path.begin(),path.end(),'/','\\');
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path,path.data(),path.size());

    WSADATA data;
    if (WSAStartup(MAKEWORD(2,2),&data)) return -1;
    struct Cleanup { ~Cleanup() { WSACleanup(); } } cleanup;
    const int id=query::monitor(request(address,"j/clients"),pid,size.right,size.bottom);
    return id<0 ? -1 : query::output(request(address,"j/monitors"),id);
}

// The game proxy lives for the process. A one-shot pool item replaces a
// permanent polling thread. Never publish a reply for a previous window.
DWORD WINAPI poll(void *) {
    auto stamp = result.load();
    int value = -1;
    try {
        value = detect(watched.load());
    } catch (...) {
        // Compositor detection is optional.
    }
    result.compare_exchange_strong(stamp,(stamp & ~uint64_t{3}) | uint64_t(value+1));
    pending = false;
    return 0;
}
}

void window(HWND hwnd) {
    if (watched.load()==hwnd || watched.exchange(hwnd)==hwnd) return;
    auto stamp = result.load();
    while (!result.compare_exchange_weak(stamp,(stamp|3)+1)) {}
    nextPoll = 0;
}
int stereo() {
    const auto now = GetTickCount64();
    if (watched.load() && now>=nextPoll.load() && !pending.exchange(true)) {
        nextPoll = now+1000;
        if (!QueueUserWorkItem(poll,nullptr,WT_EXECUTEDEFAULT)) pending = false;
    }
    return int(result.load()&3)-1;
}
}
