#include <Utilitys/Communication/Communication.hpp>
#include <Utilitys/VMP.hpp>
#include <RBX/task_scheduler/task_scheduler.hpp>
#include <Utilitys/Globals.hpp>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <chrono>
#include <cstdint>


static std::string ReadPortOverride(const char* Key, const char* Fallback)
{
    if (Shared::module_folder.empty())
        return Fallback;
    std::ifstream File(Shared::module_folder / "ports.txt");
    std::string Line;
    while (std::getline(File, Line))
    {
        const auto Pos = Line.find('=');
        if (Pos == std::string::npos)
            continue;
        if (Line.substr(0, Pos) == Key)
            return Line.substr(Pos + 1);
    }
    return Fallback;
}

bool ReadExactSocket(SOCKET Socket, void* Buffer, size_t Size)
{
    size_t Total = 0;
    char* Out = static_cast<char*>(Buffer);
    while (Total < Size)
    {
        int Received = recv(Socket, Out + Total, static_cast<int>(Size - Total), 0);
        if (Received <= 0)
            return false;

        Total += static_cast<size_t>(Received);
    }

    return true;
}

void TcpServer()
{
    // Covers the listener setup, which holds the 127.0.0.1:1212 identity.
    // The region deliberately stops before the accept loop: `while (true)`
    // never exits, so an End marker behind it would be dead code and MSVC
    // would strip it before VMProtect ran.
    LUNAR_VMP_MUTATION("TcpServer");

    WSADATA Wsa;
    if (WSAStartup(MAKEWORD(2, 2), &Wsa) != 0)
        return;

    SOCKET ListenSocket = INVALID_SOCKET;
    SOCKET ClientSocket = INVALID_SOCKET;

    addrinfo Hints{};
    addrinfo* Result = nullptr;

    Hints.ai_family = AF_INET;
    Hints.ai_socktype = SOCK_STREAM;
    Hints.ai_protocol = IPPROTO_TCP;
    Hints.ai_flags = AI_PASSIVE;

    static const std::string ExecPort = ReadPortOverride("exec", "1212");
    if (getaddrinfo(("127.0.0.1"), ExecPort.c_str(), &Hints, &Result) != 0)
    {
        WSACleanup();
        return;
    }

    ListenSocket = socket(Result->ai_family, Result->ai_socktype, Result->ai_protocol);
    if (ListenSocket == INVALID_SOCKET)
    {
        freeaddrinfo(Result);
        WSACleanup();
        return;
    }

    BOOL Opt = TRUE;
    setsockopt(ListenSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&Opt), sizeof(Opt));
    if (bind(ListenSocket, Result->ai_addr, static_cast<int>(Result->ai_addrlen)) == SOCKET_ERROR)
    {
        closesocket(ListenSocket);
        freeaddrinfo(Result);
        WSACleanup();
        return;
    }

    freeaddrinfo(Result);
    if (listen(ListenSocket, SOMAXCONN) == SOCKET_ERROR)
    {
        closesocket(ListenSocket);
        WSACleanup();
        return;
    }

    LUNAR_VMP_END();

    while (true)
    {
        ClientSocket = accept(ListenSocket, nullptr, nullptr);
        if (ClientSocket == INVALID_SOCKET)
        {
            Sleep(100);
            continue;
        }

        uint32_t NetLen = 0;
        if (!ReadExactSocket(ClientSocket, &NetLen, sizeof(NetLen)))
        {
            closesocket(ClientSocket);
            continue;
        }

        uint32_t ScriptLen = ntohl(NetLen);
        if (ScriptLen == 0 || ScriptLen > (8 * 1024 * 1024))
        {
            closesocket(ClientSocket);
            continue;
        }

        std::vector<char> Buffer(ScriptLen);
        if (!ReadExactSocket(ClientSocket, Buffer.data(), ScriptLen))
        {
            closesocket(ClientSocket);
            continue;
        }

        std::string Script(Buffer.data(), Buffer.size());
        task_scheduler::RequestExecution(Script);

        closesocket(ClientSocket);
    }

    closesocket(ListenSocket);
    WSACleanup();
}

void Communication::Initialize()
{
    LUNAR_VMP_MUTATION("Communication::Initialize");
    std::thread(TcpServer).detach();
    LUNAR_VMP_END();
}

namespace ConsoleChannel
{
    static std::mutex g_Mutex;
    static std::condition_variable g_Cv;
    static std::deque<std::string> g_Queue;
    static bool g_Started = false;
    static SOCKET g_Sock = INVALID_SOCKET;

    static void CloseSock()
    {
        if (g_Sock != INVALID_SOCKET)
        {
            closesocket(g_Sock);
            g_Sock = INVALID_SOCKET;
        }
    }

    static bool EnsureConnected()
    {
        // Holds the 127.0.0.1:1213 console-redirect identity.
        LUNAR_VMP_MUTATION("ConsoleChannel::EnsureConnected");

        if (g_Sock != INVALID_SOCKET)
            return true;

        SOCKET S = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (S == INVALID_SOCKET)
            return false;

        sockaddr_in Addr{};
        Addr.sin_family = AF_INET;
        static const std::string ConsolePort = ReadPortOverride("console", "1213");
        Addr.sin_port = htons(static_cast<u_short>(std::stoi(ConsolePort)));
        Addr.sin_addr.s_addr = inet_addr(("127.0.0.1"));

        if (connect(S, reinterpret_cast<sockaddr*>(&Addr), sizeof(Addr)) == SOCKET_ERROR)
        {
            closesocket(S);
            return false;
        }

        DWORD Timeout = 300;
        setsockopt(S, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&Timeout), sizeof(Timeout));
        BOOL NoDelay = TRUE;
        setsockopt(S, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&NoDelay), sizeof(NoDelay));

        g_Sock = S;
        LUNAR_VMP_END();
        return true;
    }

    static bool SendAll(SOCKET S, const char* Data, size_t Size)
    {
        size_t Total = 0;
        while (Total < Size)
        {
            int Sent = send(S, Data + Total, static_cast<int>(Size - Total), 0);
            if (Sent <= 0)
                return false;
            Total += static_cast<size_t>(Sent);
        }
        return true;
    }

    static void Worker()
    {
        WSADATA Wsa;
        WSAStartup(MAKEWORD(2, 2), &Wsa);

        std::vector<std::string> Batch;
        while (true)
        {
            {
                std::unique_lock<std::mutex> Lock(g_Mutex);
                g_Cv.wait_for(Lock, std::chrono::milliseconds(300),
                    [] { return !g_Queue.empty(); });
                if (g_Queue.empty())
                    continue;
                Batch.assign(std::make_move_iterator(g_Queue.begin()),
                    std::make_move_iterator(g_Queue.end()));
                g_Queue.clear();
            }

            bool Connected = true;
            for (const std::string& Frame : Batch)
            {
                if (!EnsureConnected())
                {
                    Connected = false;
                    break;
                }
                if (!SendAll(g_Sock, Frame.data(), Frame.size()))
                {
                    CloseSock();
                    if (EnsureConnected())
                    {
                        if (!SendAll(g_Sock, Frame.data(), Frame.size()))
                        {
                            CloseSock();
                            Connected = false;
                            break;
                        }
                    }
                    else
                    {
                        Connected = false;
                        break;
                    }
                }
            }
            Batch.clear();

            if (!Connected)
                Sleep(400);
        }
    }

    void Enqueue(char Level, const char* Data, size_t Size)
    {
        if (!Data || Size == 0)
            return;
        if (Size > (400 * 1024))
            Size = 400 * 1024;

        {
            std::lock_guard<std::mutex> Lock(g_Mutex);
            if (!g_Started)
            {
                g_Started = true;
                std::thread(Worker).detach();
            }
        }

        const uint32_t PayloadLen = static_cast<uint32_t>(Size) + 1;
        std::string Frame;
        Frame.reserve(4 + PayloadLen);
        Frame.push_back(static_cast<char>((PayloadLen >> 24) & 0xFF));
        Frame.push_back(static_cast<char>((PayloadLen >> 16) & 0xFF));
        Frame.push_back(static_cast<char>((PayloadLen >> 8) & 0xFF));
        Frame.push_back(static_cast<char>(PayloadLen & 0xFF));
        Frame.push_back(Level);
        Frame.append(Data, Size);

        {
            std::lock_guard<std::mutex> Lock(g_Mutex);
            if (g_Queue.size() >= 512)
                g_Queue.pop_front();
            g_Queue.push_back(std::move(Frame));
        }
        g_Cv.notify_one();
    }
}