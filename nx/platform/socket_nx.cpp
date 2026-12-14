// No network: the game's servers are gone. Every call fails the way it does on a console without a connection, so the
// game goes on offline.

#include <rex/platform/socket.h>
#include <rex/platform/thread.h>

#include <algorithm>

namespace rex::platform {

constexpr u32 kNetworkIsDown = 10050; // WSAENETDOWN

int SocketClose(SocketHandle) { return -1; }
int SocketIOCTL(SocketHandle, u32, u8*) { return -1; }
int SocketPrepare(SocketHandle, WaitHandle*) { return -1; }
bool IsSocketWouldBlock() { return false; }
u32 GetSocketError() { return kNetworkIsDown; }

int PollSockets(std::span<const SocketWait>, std::span<SocketReady> ready) {
    std::ranges::fill(ready, SocketReady::kNone);
    return -1;
}

WaitResult WaitSockets(std::span<const SocketWait>, bool, std::chrono::milliseconds) { return WaitResult::kFailed; }

Socket Socket::Create(i32, i32, i32) { return Socket(); }
i32 Socket::Connect(const sockaddr*, i32) const { return -1; }
i32 Socket::Bind(const sockaddr*, i32) const { return -1; }
i32 Socket::GetLocalName(sockaddr*, i32*) const { return -1; }
i32 Socket::GetPeerName(sockaddr*, i32*) const { return -1; }
i32 Socket::Listen(i32) const { return -1; }
Socket Socket::Accept(sockaddr*, i32*) const { return Socket(); }
i32 Socket::Shutdown(i32) const { return -1; }
i32 Socket::Recv(void*, i32, i32) const { return -1; }
i32 Socket::RecvFrom(void*, i32, i32, sockaddr*, i32*) const { return -1; }
i32 Socket::Send(const void*, i32, i32) const { return -1; }
i32 Socket::SendTo(const void*, i32, i32, const sockaddr*, i32) const { return -1; }
i32 Socket::SetOption(i32, i32, const void*, i32) const { return -1; }
i32 Socket::GetOption(i32, i32, void*, i32*) const { return -1; }

} // namespace rex::platform
