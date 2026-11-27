#include "BridgeSupport.hpp"
#include "BridgeSurface.hpp"

#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "winhttp.lib")

// Optional pump driver. The module scheduler is the same service the existing Lua
// environment bootstraps use, so linking it here is not a new dependency. Define
// EB_WS_NO_SCHEDULER to build the bridge without it and drive __ebws_pump() from
// the host instead.
#if !defined(EB_WS_NO_SCHEDULER)
namespace task_scheduler
{
    void RequestExecution(std::string Script);
}
#endif

namespace
{
    using bridge::TValue;

    constexpr const char* kInternalLib = "__ebws";
    constexpr const char* kRegistryName = "__ebws_reg";
    constexpr std::size_t kMaxQueuedEvents = 4096;
    constexpr std::size_t kMaxPendingSends = 256;
    constexpr int kMaxEventsPerPump = 512;

    const wchar_t* const kUserAgent =
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";

    enum WsState
    {
        WsConnecting = 0,
        WsOpen,
        WsClosing,
        WsClosed,
        WsFailed
    };

    enum WsEventKind
    {
        WsOpenEvent = 0,
        WsMessageEvent,
        WsCloseEvent,
        WsErrorEvent
    };

    struct WsEvent
    {
        WsEventKind Kind = WsMessageEvent;
        std::string Data;
    };

    struct WsTarget
    {
        std::wstring Host;
        std::wstring Path;
        INTERNET_PORT Port = 80;
        bool Secure = false;
        bool Valid = false;
    };

    struct WsSocket
    {
        std::uint64_t Id = 0;
        std::string Url;

        std::atomic<int> State{ WsConnecting };
        std::atomic<bool> StopRequested{ false };
        std::atomic<bool> CloseQueued{ false };
        std::atomic<bool> HandlesClosed{ false };

        std::mutex HandleMutex;
        HINTERNET Session = nullptr;
        HINTERNET Client = nullptr;
        HINTERNET Socket = nullptr;

        std::mutex EventMutex;
        std::deque<WsEvent> Events;
        std::size_t DroppedEvents = 0;

        std::mutex SendMutex;
        std::deque<std::string> PendingSends;
    };

    std::mutex g_RegistryMutex;
    std::unordered_map<std::uint64_t, std::shared_ptr<WsSocket>> g_Sockets;
    std::atomic<std::uint64_t> g_NextId{ 1 };
    std::atomic<long> g_OpenedSockets{ 0 };
    std::atomic<long> g_FiredEvents{ 0 };
    std::atomic<long> g_Errors{ 0 };
    std::atomic<long> g_PumpCalls{ 0 };
    std::atomic<bool> g_Installed{ false };

    std::wstring Widen(const std::string& Text)
    {
        if (Text.empty())
            return {};
        const int Size = MultiByteToWideChar(CP_UTF8, 0, Text.data(), static_cast<int>(Text.size()), nullptr, 0);
        if (Size <= 0)
            return {};
        std::wstring Out(static_cast<std::size_t>(Size), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, Text.data(), static_cast<int>(Text.size()), Out.data(), Size);
        return Out;
    }

    bool ParseTarget(const std::string& Url, WsTarget& Out)
    {
        std::string Rest = Url;
        if (Rest.rfind("wss://", 0) == 0)
        {
            Out.Secure = true;
            Out.Port = 443;
            Rest = Rest.substr(6);
        }
        else if (Rest.rfind("ws://", 0) == 0)
        {
            Out.Secure = false;
            Out.Port = 80;
            Rest = Rest.substr(5);
        }
        else
        {
            return false;
        }

        const std::size_t Slash = Rest.find('/');
        std::string Authority = Slash == std::string::npos ? Rest : Rest.substr(0, Slash);
        const std::string Path = Slash == std::string::npos ? "/" : Rest.substr(Slash);
        if (Authority.empty())
            return false;

        const std::size_t Colon = Authority.find(':');
        if (Colon != std::string::npos)
        {
            const std::string Digits = Authority.substr(Colon + 1);
            Authority.resize(Colon);
            if (Digits.empty() || Digits.size() > 5 || Digits.find_first_not_of("0123456789") != std::string::npos)
                return false;
            const unsigned long Port = std::strtoul(Digits.c_str(), nullptr, 10);
            if (Port == 0 || Port > 65535)
                return false;
            Out.Port = static_cast<INTERNET_PORT>(Port);
        }
        if (Authority.empty())
            return false;

        Out.Host = Widen(Authority);
        Out.Path = Widen(Path);
        Out.Valid = !Out.Host.empty();
        return Out.Valid;
    }

    bool IsValidUtf8(const std::string& Text)
    {
        const unsigned char* Bytes = reinterpret_cast<const unsigned char*>(Text.data());
        const std::size_t Length = Text.size();
        for (std::size_t i = 0; i < Length;)
        {
            if (Bytes[i] <= 0x7F)
            {
                if (Bytes[i] == 0 && Length > 1)
                    return false;
                i += 1;
            }
            else if ((Bytes[i] & 0xE0) == 0xC0)
            {
                if (i + 1 >= Length || (Bytes[i + 1] & 0xC0) != 0x80 || Bytes[i] < 0xC2)
                    return false;
                i += 2;
            }
            else if ((Bytes[i] & 0xF0) == 0xE0)
            {
                if (i + 2 >= Length || (Bytes[i + 1] & 0xC0) != 0x80 || (Bytes[i + 2] & 0xC0) != 0x80)
                    return false;
                i += 3;
            }
            else if ((Bytes[i] & 0xF8) == 0xF0)
            {
                if (i + 3 >= Length || (Bytes[i + 1] & 0xC0) != 0x80 || (Bytes[i + 2] & 0xC0) != 0x80 || (Bytes[i + 3] & 0xC0) != 0x80)
                    return false;
                i += 4;
            }
            else
            {
                return false;
            }
        }
        return true;
    }

    std::string StateName(int State)
    {
        switch (State)
        {
        case WsConnecting: return "connecting";
        case WsOpen: return "open";
        case WsClosing: return "closing";
        case WsClosed: return "closed";
        case WsFailed: return "failed";
        default: return "unknown";
        }
    }

    std::string StepFailure(int Step, DWORD Reason)
    {
        char Text[160] = {};
        snprintf(Text, sizeof(Text), "the websocket handshake failed at step %d (%lu)", Step, static_cast<unsigned long>(Reason));
        return Text;
    }

    void QueueEvent(const std::shared_ptr<WsSocket>& Sock, WsEventKind Kind, const std::string& Data)
    {
        std::lock_guard<std::mutex> Lock(Sock->EventMutex);
        if (Sock->Events.size() >= kMaxQueuedEvents)
        {
            Sock->DroppedEvents += 1;
            return;
        }
        WsEvent Event;
        Event.Kind = Kind;
        Event.Data = Data;
        Sock->Events.push_back(std::move(Event));
    }

    void QueueCloseOnce(const std::shared_ptr<WsSocket>& Sock)
    {
        if (Sock->CloseQueued.exchange(true))
            return;
        QueueEvent(Sock, WsCloseEvent, std::string());
    }

    void CloseHandles(const std::shared_ptr<WsSocket>& Sock)
    {
        std::lock_guard<std::mutex> Lock(Sock->HandleMutex);
        if (Sock->HandlesClosed.exchange(true))
            return;
        if (Sock->Socket)
        {
            WinHttpCloseHandle(Sock->Socket);
            Sock->Socket = nullptr;
        }
        if (Sock->Client)
        {
            WinHttpCloseHandle(Sock->Client);
            Sock->Client = nullptr;
        }
        if (Sock->Session)
        {
            WinHttpCloseHandle(Sock->Session);
            Sock->Session = nullptr;
        }
    }

    std::shared_ptr<WsSocket> FindSocket(std::uint64_t Id)
    {
        std::lock_guard<std::mutex> Lock(g_RegistryMutex);
        const auto Entry = g_Sockets.find(Id);
        return Entry == g_Sockets.end() ? nullptr : Entry->second;
    }

    void DropSocket(std::uint64_t Id)
    {
        std::shared_ptr<WsSocket> Dropped;
        {
            std::lock_guard<std::mutex> Lock(g_RegistryMutex);
            const auto Entry = g_Sockets.find(Id);
            if (Entry == g_Sockets.end())
                return;
            Dropped = Entry->second;
            g_Sockets.erase(Entry);
        }
        if (Dropped)
        {
            Dropped->StopRequested = true;
            std::thread([Dropped]() { CloseHandles(Dropped); }).detach();
        }
    }

    bool SendNow(const std::shared_ptr<WsSocket>& Sock, const std::string& Data, std::string& Error)
    {
        HINTERNET Handle = nullptr;
        {
            std::lock_guard<std::mutex> Lock(Sock->HandleMutex);
            Handle = Sock->Socket;
        }
        if (!Handle)
        {
            Error = "the socket is not open";
            return false;
        }

        const bool Text = IsValidUtf8(Data);
        const DWORD Status = WinHttpWebSocketSend(Handle,
            Text ? WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,
            const_cast<char*>(Data.data()), static_cast<DWORD>(Data.size()));
        if (Status != NO_ERROR)
        {
            char Text2[96] = {};
            snprintf(Text2, sizeof(Text2), "the message could not be sent (%lu)", static_cast<unsigned long>(Status));
            Error = Text2;
            return false;
        }
        return true;
    }

    void FlushPendingSends(const std::shared_ptr<WsSocket>& Sock)
    {
        std::deque<std::string> Pending;
        {
            std::lock_guard<std::mutex> Lock(Sock->SendMutex);
            Pending.swap(Sock->PendingSends);
        }
        for (const std::string& Message : Pending)
        {
            std::string Error;
            if (!SendNow(Sock, Message, Error))
            {
                QueueEvent(Sock, WsErrorEvent, Error);
                break;
            }
        }
    }

    void ReaderWorker(std::shared_ptr<WsSocket> Sock)
    {
        std::string Message;
        std::vector<char> Buffer(8192);

        for (;;)
        {
            if (Sock->StopRequested.load())
                break;

            HINTERNET Handle = nullptr;
            {
                std::lock_guard<std::mutex> Lock(Sock->HandleMutex);
                Handle = Sock->Socket;
            }
            if (!Handle)
                break;

            DWORD Read = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE Kind = WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE;
            const DWORD Status = WinHttpWebSocketReceive(Handle, Buffer.data(),
                static_cast<DWORD>(Buffer.size()), &Read, &Kind);
            if (Status != NO_ERROR)
            {
                if (!Sock->StopRequested.exchange(true))
                {
                    Sock->State = WsFailed;
                    g_Errors.fetch_add(1);
                    char Text[96] = {};
                    snprintf(Text, sizeof(Text), "receive failed (%lu)", static_cast<unsigned long>(Status));
                    QueueEvent(Sock, WsErrorEvent, Text);
                }
                break;
            }

            if (Kind == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)
            {
                Sock->State = WsClosed;
                QueueCloseOnce(Sock);
                break;
            }

            if (Read > 0)
                Message.append(Buffer.data(), Read);

            const bool Complete = Kind == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE ||
                Kind == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
            if (!Complete)
                continue;

            QueueEvent(Sock, WsMessageEvent, Message);
            Message.clear();
        }

        CloseHandles(Sock);
    }

    void ConnectWorker(std::shared_ptr<WsSocket> Sock, WsTarget Target)
    {
        std::string Failure;
        int Step = 0;
        DWORD Reason = 0;

        HINTERNET Session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_NO_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET Client = nullptr;
        HINTERNET Request = nullptr;
        HINTERNET WebSocket = nullptr;

        if (!Session)
        {
            Failure = "the connection could not be opened";
        }
        else
        {
            WinHttpSetTimeouts(Session, 10000, 10000, 10000, 15000);
            Client = WinHttpConnect(Session, Target.Host.c_str(), Target.Port, 0);
            if (!Client)
            {
                Step = 1;
                Reason = GetLastError();
                Failure = StepFailure(Step, Reason);
            }
        }

        if (Failure.empty())
        {
            Request = WinHttpOpenRequest(Client, L"GET", Target.Path.c_str(), nullptr,
                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                Target.Secure ? WINHTTP_FLAG_SECURE : 0);
            if (!Request)
            {
                Step = 2;
                Reason = GetLastError();
                Failure = StepFailure(Step, Reason);
            }
        }

        if (Failure.empty())
        {
            if (Target.Secure)
            {
                DWORD Relax = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                    SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
                WinHttpSetOption(Request, WINHTTP_OPTION_SECURITY_FLAGS, &Relax, sizeof(Relax));
            }

            if (!WinHttpSetOption(Request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0))
            {
                Step = 3;
                Reason = GetLastError();
                Failure = StepFailure(Step, Reason);
            }
            else if (!WinHttpSendRequest(Request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
            {
                Step = 4;
                Reason = GetLastError();
                Failure = StepFailure(Step, Reason);
            }
            else if (!WinHttpReceiveResponse(Request, nullptr))
            {
                Step = 5;
                Reason = GetLastError();
                Failure = StepFailure(Step, Reason);
            }
            else
            {
                WebSocket = WinHttpWebSocketCompleteUpgrade(Request, 0);
                if (!WebSocket)
                {
                    Step = 6;
                    Reason = GetLastError();
                    Failure = StepFailure(Step, Reason);
                }
            }
        }

        if (Request)
        {
            WinHttpCloseHandle(Request);
            Request = nullptr;
        }

        if (!Failure.empty())
        {
            if (WebSocket)
                WinHttpCloseHandle(WebSocket);
            if (Client)
                WinHttpCloseHandle(Client);
            if (Session)
                WinHttpCloseHandle(Session);

            Sock->HandlesClosed = true;
            Sock->State = WsFailed;
            g_Errors.fetch_add(1);
            QueueEvent(Sock, WsErrorEvent, Failure);
            return;
        }

        if (Sock->StopRequested.load())
        {
            WinHttpCloseHandle(WebSocket);
            WinHttpCloseHandle(Client);
            WinHttpCloseHandle(Session);
            Sock->HandlesClosed = true;
            Sock->State = WsClosed;
            return;
        }

        {
            std::lock_guard<std::mutex> Lock(Sock->HandleMutex);
            Sock->Session = Session;
            Sock->Client = Client;
            Sock->Socket = WebSocket;
            // A quiet server must not make the pump thread look dead, so the receive
            // timeout stays large after the handshake.
            WinHttpSetTimeouts(Session, 10000, 10000, 10000, 0x7FFFFFFF);
        }

        Sock->State = WsOpen;
        g_OpenedSockets.fetch_add(1);
        FlushPendingSends(Sock);
        QueueEvent(Sock, WsOpenEvent, std::string());
        std::thread(ReaderWorker, Sock).detach();
    }


    // ------------------------------------------------------------------
    // Lua surface
    // ------------------------------------------------------------------

    const char* EventFieldName(WsEventKind Kind)
    {
        switch (Kind)
        {
        case WsOpenEvent: return "OnOpen";
        case WsMessageEvent: return "OnMessage";
        case WsCloseEvent: return "OnClose";
        case WsErrorEvent: return "OnError";
        default: return "OnMessage";
        }
    }

    int __cdecl WsConnect(lua_State* L)
    {
        const char* UrlText = nullptr;
        std::size_t UrlLength = 0;
        if (!rbxbridge::ArgumentString(L, 1, &UrlText, &UrlLength) || !UrlText || UrlLength == 0)
        {
            bridge::PushNil(L);
            bridge::PushString(L, "WebSocket.connect(url): url must be a non-empty string");
            return 2;
        }

        const std::string Url(UrlText, UrlLength);
        WsTarget Target;
        if (!ParseTarget(Url, Target))
        {
            bridge::PushNil(L);
            bridge::PushString(L, "WebSocket.connect(url): expected a ws:// or wss:// url");
            return 2;
        }

        TValue Registry;
        if (!bridge::GetGlobalValue(L, kRegistryName, Registry) || !bridge::IsTable(Registry))
        {
            bridge::PushNil(L);
            bridge::PushString(L, "WebSocket.connect: registry is missing, call RegisterWSBridge first");
            return 2;
        }

        auto Sock = std::make_shared<WsSocket>();
        Sock->Id = g_NextId.fetch_add(1);
        Sock->Url = Url;
        {
            std::lock_guard<std::mutex> Lock(g_RegistryMutex);
            g_Sockets[Sock->Id] = Sock;
        }
        std::thread(ConnectWorker, Sock, Target).detach();

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Object;
        if (!bridge::MakeTable(L, Object))
        {
            bridge::RestoreTop(L, Save);
            bridge::PushNil(L);
            bridge::PushString(L, "WebSocket.connect: out of stack space");
            return 2;
        }

        bridge::SetFieldInt(L, Object.value, "_id", static_cast<int>(Sock->Id));
        bridge::SetFieldString(L, Object.value, "Url", Url);
        bridge::SetFieldString(L, Object.value, "ReadyState", "connecting");

        TValue Api;
        if (bridge::GetGlobalValue(L, kInternalLib, Api) && bridge::IsTable(Api))
        {
            TValue Function;
            if (bridge::GetFieldAny(L, Api, "method_send", Function) && bridge::IsFunction(Function))
                bridge::SetFieldValue(L, Object.value, "Send", Function);

            if (bridge::GetFieldAny(L, Api, "method_close", Function) && bridge::IsFunction(Function))
                bridge::SetFieldValue(L, Object.value, "Close", Function);

            if (bridge::GetFieldAny(L, Api, "event_connect", Function) && bridge::IsFunction(Function))
            {
                static const char* const kEventNames[] = { "OnOpen", "OnMessage", "OnClose", "OnError" };
                for (const char* Name : kEventNames)
                {
                    const std::ptrdiff_t EventSave = bridge::SavedTop(L);
                    TValue Event;
                    if (bridge::MakeTable(L, Event))
                    {
                        bridge::SetFieldInt(L, Event.value, "_n", 0);
                        bridge::SetFieldValue(L, Event.value, "Connect", Function);

                        TValue Subs;
                        if (bridge::MakeTable(L, Subs))
                            bridge::SetFieldValue(L, Event.value, "_subs", Subs);

                        bridge::SetFieldValue(L, Object.value, Name, Event);
                    }
                    bridge::RestoreTop(L, EventSave);
                }
            }
        }

        bridge::SetIndexValue(L, Registry.value, static_cast<int>(Sock->Id), Object);
        bridge::RestoreTop(L, Save);

        bridge::PushValueCopy(L, Object);
        return 1;
    }

    int __cdecl WsMethodSend(lua_State* L)
    {
        TValue* Self = rbxbridge::Argument(L, 1);
        TValue* Message = rbxbridge::Argument(L, 2);
        if (!Self || !bridge::IsTable(*Self) || !Message)
        {
            bridge::PushBool(L, false);
            bridge::PushString(L, "WebSocket.Send: call it as ws:Send(message)");
            return 2;
        }

        TValue IdValue;
        if (!bridge::GetFieldAny(L, *Self, "_id", IdValue))
        {
            bridge::PushBool(L, false);
            bridge::PushString(L, "WebSocket.Send: this table is not a bridge socket");
            return 2;
        }

        std::string Data;
        if (Message->tt == rbxbridge::LuaTString)
        {
            Data = bridge::StringValue(*Message);
        }
        else if (Message->tt == rbxbridge::LuaTNumber)
        {
            char Text[64] = {};
            snprintf(Text, sizeof(Text), "%.17g", bridge::NumberValue(*Message, 0.0));
            Data = Text;
        }
        else
        {
            bridge::PushBool(L, false);
            bridge::PushString(L, "WebSocket.Send: message must be a string or a number");
            return 2;
        }

        const std::uint64_t Id = IdValue.value;
        const auto Sock = FindSocket(Id);
        if (!Sock)
        {
            bridge::PushBool(L, false);
            bridge::PushString(L, "WebSocket.Send: the socket is gone");
            return 2;
        }

        if (Sock->State.load() == WsConnecting)
        {
            std::lock_guard<std::mutex> Lock(Sock->SendMutex);
            if (Sock->PendingSends.size() >= kMaxPendingSends)
            {
                bridge::PushBool(L, false);
                bridge::PushString(L, "WebSocket.Send: too many messages queued while connecting");
                return 2;
            }
            Sock->PendingSends.push_back(Data);
            bridge::PushBool(L, true);
            return 1;
        }

        std::string Error;
        if (!SendNow(Sock, Data, Error))
        {
            bridge::PushBool(L, false);
            bridge::PushString(L, Error);
            return 2;
        }

        bridge::PushBool(L, true);
        return 1;
    }

    int __cdecl WsMethodClose(lua_State* L)
    {
        TValue* Self = rbxbridge::Argument(L, 1);
        TValue IdValue;
        if (!Self || !bridge::IsTable(*Self) || !bridge::GetFieldAny(L, *Self, "_id", IdValue))
            return 0;

        const auto Sock = FindSocket(IdValue.value);
        if (!Sock)
            return 0;

        const int Previous = Sock->State.exchange(WsClosing);
        if (Previous == WsClosed || Previous == WsFailed)
        {
            QueueCloseOnce(Sock);
            return 0;
        }

        Sock->StopRequested = true;
        HINTERNET Handle = nullptr;
        {
            std::lock_guard<std::mutex> Lock(Sock->HandleMutex);
            Handle = Sock->Socket;
        }
        if (Handle)
            WinHttpWebSocketClose(Handle, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);

        // A peer that ignores the close frame must not pin the receive thread. The
        // forced handle close after a grace period is the same trade the existing
        // libs/websocket implementation makes.
        std::thread([Sock]()
        {
            Sleep(1500);
            CloseHandles(Sock);
            Sock->State = WsClosed;
            QueueCloseOnce(Sock);
        }).detach();

        return 0;
    }

    int __cdecl WsEventConnect(lua_State* L)
    {
        TValue* Event = rbxbridge::Argument(L, 1);
        TValue* Callback = rbxbridge::Argument(L, 2);
        if (!Event || !bridge::IsTable(*Event) || !Callback || !bridge::IsFunction(*Callback))
        {
            bridge::PushBool(L, false);
            bridge::PushString(L, "Event:Connect expects a function");
            return 2;
        }

        TValue Subs;
        if (!bridge::GetFieldAny(L, *Event, "_subs", Subs) || !bridge::IsTable(Subs))
        {
            bridge::PushBool(L, false);
            bridge::PushString(L, "Event:Connect: this event is no longer connected to a socket");
            return 2;
        }

        TValue CountValue;
        int Count = 0;
        if (bridge::GetFieldAny(L, *Event, "_n", CountValue))
            Count = static_cast<int>(bridge::NumberValue(CountValue, 0.0));
        if (Count < 0)
            Count = 0;
        Count += 1;

        bridge::SetFieldInt(L, Event->value, "_n", Count);
        bridge::SetIndexValue(L, Subs.value, Count, *Callback);
        bridge::PushInteger(L, Count);
        return 1;
    }

    bool DispatchEvent(lua_State* L, const TValue& Registry, std::uint64_t Id, const WsEvent& Event)
    {
        TValue Object;
        if (!bridge::GetIndexAny(L, Registry, static_cast<int>(Id), Object) || !bridge::IsTable(Object))
            return false;

        const auto Sock = FindSocket(Id);
        if (Sock)
            bridge::SetFieldString(L, Object.value, "ReadyState", StateName(Sock->State.load()));

        TValue EventTable;
        if (!bridge::GetFieldAny(L, Object, EventFieldName(Event.Kind), EventTable) || !bridge::IsTable(EventTable))
            return false;

        TValue Subs;
        if (!bridge::GetFieldAny(L, EventTable, "_subs", Subs) || !bridge::IsTable(Subs))
            return false;

        TValue CountValue;
        int Count = 0;
        if (bridge::GetFieldAny(L, EventTable, "_n", CountValue))
            Count = static_cast<int>(bridge::NumberValue(CountValue, 0.0));

        const std::ptrdiff_t Save = bridge::SavedTop(L);
        TValue Payload{};
        bool HavePayload = false;
        if (Event.Kind == WsMessageEvent || Event.Kind == WsErrorEvent)
        {
            if (bridge::PushString(L, Event.Data))
            {
                TValue* Slot = bridge::SlotAt(L, Save);
                if (Slot)
                {
                    Payload = *Slot;
                    HavePayload = true;
                }
            }
        }

        bool Fired = false;
        for (int i = 1; i <= Count; ++i)
        {
            TValue Callback;
            if (!bridge::GetIndexAny(L, Subs, i, Callback) || !bridge::IsFunction(Callback))
                continue;

            bool Ok = false;
            TValue Result;
            if (!bridge::ProtectedCall(L, Callback, HavePayload ? &Payload : nullptr, HavePayload ? 1 : 0, Ok, Result))
                continue;
            Fired = true;
            g_FiredEvents.fetch_add(1);
        }

        bridge::RestoreTop(L, Save);
        return Fired;
    }

    int __cdecl WsPump(lua_State* L)
    {
        g_PumpCalls.fetch_add(1);

        int Budget = static_cast<int>(rbxbridge::ArgumentNumber(L, 1, 64.0));
        if (Budget <= 0)
            Budget = 64;
        if (Budget > kMaxEventsPerPump)
            Budget = kMaxEventsPerPump;

        struct Batch
        {
            std::uint64_t Id = 0;
            std::vector<WsEvent> Items;
        };

        std::vector<Batch> Batches;
        {
            std::lock_guard<std::mutex> Lock(g_RegistryMutex);
            for (auto& Entry : g_Sockets)
            {
                if (Budget <= 0)
                    break;

                Batch Item;
                Item.Id = Entry.first;
                {
                    std::lock_guard<std::mutex> EventLock(Entry.second->EventMutex);
                    while (!Entry.second->Events.empty() && static_cast<int>(Item.Items.size()) < Budget)
                    {
                        Item.Items.push_back(std::move(Entry.second->Events.front()));
                        Entry.second->Events.pop_front();
                    }
                }

                Budget -= static_cast<int>(Item.Items.size());
                if (!Item.Items.empty())
                    Batches.push_back(std::move(Item));
            }
        }

        int Fired = 0;
        TValue Registry;
        const bool HaveRegistry = bridge::GetGlobalValue(L, kRegistryName, Registry) && bridge::IsTable(Registry);
        for (const Batch& Item : Batches)
        {
            for (const WsEvent& Event : Item.Items)
            {
                if (DispatchEvent(L, Registry, Item.Id, Event))
                    Fired += 1;
            }
        }

        bridge::PushInteger(L, Fired);
        return 1;
    }

    int __cdecl WsStateFn(lua_State* L)
    {
        const std::uint64_t Id = static_cast<std::uint64_t>(rbxbridge::ArgumentNumber(L, 1, 0.0));
        const auto Sock = FindSocket(Id);
        bridge::PushString(L, StateName(Sock ? Sock->State.load() : -1));
        return 1;
    }

    int __cdecl WsInfo(lua_State* L)
    {
        std::size_t Count = 0;
        {
            std::lock_guard<std::mutex> Lock(g_RegistryMutex);
            Count = g_Sockets.size();
        }

        char Text[256] = {};
        snprintf(Text, sizeof(Text), "websocket bridge: sockets=%llu opened=%ld fired=%ld errors=%ld pumps=%ld",
            static_cast<unsigned long long>(Count), g_OpenedSockets.load(), g_FiredEvents.load(),
            g_Errors.load(), g_PumpCalls.load());
        bridge::PushString(L, Text);
        return 1;
    }

    const rbxbridge::LuaReg kInternalRegs[] =
    {
        { "connect", WsConnect },
        { "method_send", WsMethodSend },
        { "method_close", WsMethodClose },
        { "event_connect", WsEventConnect },
        { "pump", WsPump },
        { "state", WsStateFn },
        { "info", WsInfo },
        { nullptr, nullptr }
    };

    const rbxbridge::LuaReg kPublicRegs[] =
    {
        { "connect", WsConnect },
        { "Connect", WsConnect },
        { "new", WsConnect },
        { nullptr, nullptr }
    };

    const char* const kPumpDriver = R"LUA(if not __ebws_driver then
    __ebws_driver = true
    local pump = __ebws_pump
    if type(pump) == "function" and type(task) == "table" and type(task.spawn) == "function" then
        task.spawn(function()
            while true do
                pcall(pump, 64)
                task.wait(0.05)
            end
        end)
    end
end)LUA";

    void SchedulePumpDriver()
    {
#if !defined(EB_WS_NO_SCHEDULER)
        try
        {
            task_scheduler::RequestExecution(std::string(kPumpDriver));
        }
        catch (...)
        {
        }
#endif
    }
}

extern "C" void RegisterWSBridge(lua_State* L)
{
    if (!L)
        return;

    rbxbridge::Runtime& Runtime = rbxbridge::GetRuntime();
    if (!Runtime.ready)
        return;

    EngineBridge::TeardownWebSockets();

    const std::ptrdiff_t Save = bridge::SavedTop(L);

    Runtime.luaL_register(L, kInternalLib, kInternalRegs);
    bridge::RestoreTop(L, Save);

    TValue Api;
    if (!bridge::GetGlobalValue(L, kInternalLib, Api) || !bridge::IsTable(Api))
        return;

    // A fresh registry per registration: stale socket tables from a previous call must
    // not stay reachable.
    {
        const std::ptrdiff_t RegistrySave = bridge::SavedTop(L);
        TValue Fresh;
        if (bridge::MakeTable(L, Fresh))
            bridge::SetGlobalValue(L, kRegistryName, Fresh);
        bridge::RestoreTop(L, RegistrySave);
    }

    TValue Existing;
    TValue ExistingConnect;
    const bool HasWebSocket = bridge::GetGlobalValue(L, "WebSocket", Existing) && bridge::IsTable(Existing) &&
        bridge::GetFieldAny(L, Existing, "connect", ExistingConnect) && bridge::IsFunction(ExistingConnect);

    if (!HasWebSocket)
    {
        const std::ptrdiff_t PublicSave = bridge::SavedTop(L);
        Runtime.luaL_register(L, "WebSocket", kPublicRegs);
        bridge::RestoreTop(L, PublicSave);

        TValue Installed;
        if (bridge::GetGlobalValue(L, "WebSocket", Installed) && bridge::IsTable(Installed))
        {
            bridge::SetFieldBool(L, Installed.value, "_bridge", true);
            bridge::SetGlobalValue(L, "websocket", Installed);
            g_Installed = true;
        }
    }
    else
    {
        g_Installed = false;
    }

    // Always reachable under a distinct name so the bridge can be exercised even when
    // the module environment already installed its own WebSocket.
    {
        const std::ptrdiff_t AltSave = bridge::SavedTop(L);
        Runtime.luaL_register(L, "EngineBridgeWebSocket", kPublicRegs);
        bridge::RestoreTop(L, AltSave);
    }

    TValue Pump;
    if (bridge::GetFieldAny(L, Api, "pump", Pump) && bridge::IsFunction(Pump))
        bridge::SetGlobalValue(L, "__ebws_pump", Pump);

    SchedulePumpDriver();
}

namespace EngineBridge
{
    void TeardownWebSockets()
    {
        std::unordered_map<std::uint64_t, std::shared_ptr<WsSocket>> Taken;
        {
            std::lock_guard<std::mutex> Lock(g_RegistryMutex);
            Taken.swap(g_Sockets);
        }
        if (Taken.empty())
            return;

        // Never join on the caller thread: a stalled peer must not freeze a game switch.
        std::thread([Taken]()
        {
            for (const auto& Entry : Taken)
            {
                const auto& Sock = Entry.second;
                Sock->StopRequested = true;
                HINTERNET Handle = nullptr;
                {
                    std::lock_guard<std::mutex> Lock(Sock->HandleMutex);
                    Handle = Sock->Socket;
                }
                if (Handle)
                    WinHttpWebSocketClose(Handle, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
            }
            Sleep(400);
            for (const auto& Entry : Taken)
                CloseHandles(Entry.second);
        }).detach();
    }

    bool WebSocketBridgeInstalled()
    {
        return g_Installed.load();
    }
}

