#include "lua.h"
#include "lualib.h"
#include "lstate.h"
#include "lobject.h"
#include <Luau/Compiler.h>
#include <string>
#include <cstring>
#include <cstdio>
#include <vector>
#include <algorithm>
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shlobj.h>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

typedef void (*IsoPrintFn)(const char* Text, int Length);
static IsoPrintFn g_Print = nullptr;

static void Emit(const char* Text, int Length)
{
    if (g_Print)
        g_Print(Text, Length);
    else
        OutputDebugStringA(Text);
}

static std::string AnsiFromWide(const std::wstring& W)
{
    if (W.empty())
        return std::string();
    int Need = WideCharToMultiByte(CP_UTF8, 0, W.c_str(), static_cast<int>(W.size()), nullptr, 0, nullptr, nullptr);
    std::string Out(static_cast<size_t>(Need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, W.c_str(), static_cast<int>(W.size()), Out.data(), Need, nullptr, nullptr);
    return Out;
}

static std::wstring WideFromAnsi(const std::string& A)
{
    if (A.empty())
        return std::wstring();
    int Need = MultiByteToWideChar(CP_UTF8, 0, A.c_str(), static_cast<int>(A.size()), nullptr, 0);
    std::wstring Out(static_cast<size_t>(Need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, A.c_str(), static_cast<int>(A.size()), Out.data(), Need);
    return Out;
}

static std::string ModuleDir()
{
    char Path[MAX_PATH] = {};
    HMODULE Self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&ModuleDir), &Self);
    GetModuleFileNameA(Self, Path, MAX_PATH);
    std::string Full(Path);
    const size_t Pos = Full.find_last_of("\\/");
    return Pos == std::string::npos ? std::string(".") : Full.substr(0, Pos);
}

static std::string WorkspaceRoot()
{
    char Buffer[MAX_PATH] = {};
    DWORD Got = GetEnvironmentVariableA("LOCALAPPDATA", Buffer, MAX_PATH);
    std::string Root;
    if (Got > 0 && Got < MAX_PATH)
        Root = Buffer;
    else
        Root = ModuleDir();
    Root += "\\LunarExecutor\\workspace";
    const std::string Parent = Root.substr(0, Root.find_last_of('\\'));
    CreateDirectoryA(Parent.c_str(), nullptr);
    CreateDirectoryA(Root.c_str(), nullptr);
    bool Writable = false;
    {
        const std::string Probe = Root + "\.probe";
        FILE* F = nullptr;
        if (fopen_s(&F, Probe.c_str(), "wb") == 0 && F)
        {
            fwrite("x", 1, 1, F);
            fclose(F);
            DeleteFileA(Probe.c_str());
            Writable = true;
        }
    }
    if (!Writable)
    {
        Root = ModuleDir() + "\\workspace";
        CreateDirectoryA(Root.c_str(), nullptr);
    }
    return Root;
}

static std::string ResolvePath(const char* Path)
{
    std::string P = Path ? Path : "";
    for (size_t I = 0; I + 1 < P.size(); ++I)
    {
        if (P[I] == '.' && P[I + 1] == '.')
        {
            P.erase(I, 2);
            I = 0;
        }
    }
    while (!P.empty() && (P[0] == '\\' || P[0] == '/'))
        P.erase(P.begin());
    for (char& C : P)
        if (C == '/')
            C = '\\';
    return WorkspaceRoot() + "\\" + P;
}

static bool MakeDirs(const std::string& Full)
{
    std::string Cur;
    for (size_t I = 0; I < Full.size(); ++I)
    {
        Cur.push_back(Full[I]);
        if (Full[I] == '\\')
        {
            if (Cur.size() > 3)
                CreateDirectoryA(Cur.c_str(), nullptr);
        }
    }
    return true;
}

static bool ReadAll(const std::string& Full, std::string& Out)
{
    FILE* F = nullptr;
    if (fopen_s(&F, Full.c_str(), "rb") != 0 || !F)
        return false;
    fseek(F, 0, SEEK_END);
    const long Size = ftell(F);
    fseek(F, 0, SEEK_SET);
    Out.resize(static_cast<size_t>(Size < 0 ? 0 : Size));
    if (!Out.empty())
        fread(Out.data(), 1, Out.size(), F);
    fclose(F);
    return true;
}

static bool WriteAll(const std::string& Full, const std::string& Data, bool Append)
{
    MakeDirs(Full);
    FILE* F = nullptr;
    if (fopen_s(&F, Full.c_str(), Append ? "ab" : "wb") != 0 || !F)
        return false;
    if (!Data.empty())
        fwrite(Data.data(), 1, Data.size(), F);
    fclose(F);
    return true;
}

static int iso_hookclosure(lua_State* L)
{
    if (lua_type(L, 1) != LUA_TFUNCTION || lua_type(L, 2) != LUA_TFUNCTION)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    Closure* Target = reinterpret_cast<Closure*>(const_cast<void*>(lua_topointer(L, 1)));
    Closure* Replacement = reinterpret_cast<Closure*>(const_cast<void*>(lua_topointer(L, 2)));
    if (!Target || !Replacement || Target->isC || Replacement->isC || !Target->l.p || !Replacement->l.p)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (Target->l.p->nups != Replacement->l.p->nups)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    const int Nups = Target->l.p->nups;
    for (int I = 1; I <= Nups; ++I)
    {
        if (lua_getupvalue(L, 2, I))
        {
            lua_setupvalue(L, 1, I);
        }
    }
    Target->l.p = Replacement->l.p;
    lua_pushboolean(L, 1);
    return 1;
}

static int iso_hookedtarget(lua_State* L)
{
    (void)L;
    lua_pushnil(L);
    return 1;
}

static int iso_print(lua_State* L)
{
    const int N = lua_gettop(L);
    std::string Out;
    for (int I = 1; I <= N; ++I)
    {
        size_t Len = 0;
        const char* S = luaL_tolstring(L, I, &Len);
        if (!S)
            S = "nil";
        if (I > 1)
            Out += '\t';
        Out.append(S, Len);
    }
    Emit(Out.c_str(), static_cast<int>(Out.size()));
    return 0;
}

static int iso_warn(lua_State* L)
{
    return iso_print(L);
}

static std::string HttpRequestSync(const std::string& Url, const std::string& Method, const std::string& Body, const std::vector<std::pair<std::string, std::string>>& Headers, DWORD* OutStatus, std::string* OutHeaders)
{
    const std::wstring W = WideFromAnsi(Url);
    URL_COMPONENTS Comp{};
    Comp.dwStructSize = sizeof(Comp);
    Comp.dwSchemeLength = static_cast<DWORD>(-1);
    Comp.dwHostNameLength = static_cast<DWORD>(-1);
    Comp.dwUrlPathLength = static_cast<DWORD>(-1);
    Comp.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(W.c_str(), static_cast<DWORD>(W.size()), 0, &Comp))
        return std::string();
    std::wstring Host(Comp.lpszHostName, Comp.dwHostNameLength);
    std::wstring Path(Comp.lpszUrlPath, Comp.dwUrlPathLength);
    if (Comp.dwExtraInfoLength)
        Path.append(Comp.lpszExtraInfo, Comp.dwExtraInfoLength);
    HINTERNET Session = WinHttpOpen(L"lunar-vm/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!Session)
        return std::string();
    DWORD Redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(Session, WINHTTP_OPTION_REDIRECT_POLICY, &Redirect, sizeof(Redirect));
    HINTERNET Connect = WinHttpConnect(Session, Host.c_str(), Comp.nPort, 0);
    if (!Connect)
    {
        WinHttpCloseHandle(Session);
        return std::string();
    }
    const DWORD Flags = (Comp.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    const std::wstring WMethod = WideFromAnsi(Method);
    HINTERNET Request = WinHttpOpenRequest(Connect, WMethod.c_str(), Path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, Flags);
    if (!Request)
    {
        WinHttpCloseHandle(Connect);
        WinHttpCloseHandle(Session);
        return std::string();
    }
    std::wstring HeaderBlock;
    for (const auto& H : Headers)
    {
        HeaderBlock += WideFromAnsi(H.first + ": " + H.second + "\r\n");
    }
    const void* BodyPtr = Body.empty() ? WINHTTP_NO_REQUEST_DATA : Body.data();
    const DWORD BodySize = static_cast<DWORD>(Body.size());
    std::string Response;
    if (WinHttpSendRequest(Request, HeaderBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : HeaderBlock.c_str(),
                           HeaderBlock.empty() ? 0 : static_cast<DWORD>(-1), const_cast<void*>(BodyPtr), BodySize, BodySize, 0) &&
        WinHttpReceiveResponse(Request, nullptr))
    {
        DWORD Status = 0;
        DWORD StatusSize = sizeof(Status);
        WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &Status, &StatusSize, WINHTTP_NO_HEADER_INDEX);
        if (OutStatus)
            *OutStatus = Status;
        if (OutHeaders)
        {
            DWORD HeaderSize = 0;
            WinHttpQueryHeaders(Request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &HeaderSize, WINHTTP_NO_HEADER_INDEX);
            if (HeaderSize)
            {
                std::wstring Raw(HeaderSize / sizeof(wchar_t), L'\0');
                if (WinHttpQueryHeaders(Request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, Raw.data(), &HeaderSize, WINHTTP_NO_HEADER_INDEX))
                    *OutHeaders = AnsiFromWide(Raw.c_str());
            }
        }
        DWORD Available = 0;
        do
        {
            Available = 0;
            if (!WinHttpQueryDataAvailable(Request, &Available) || !Available)
                break;
            std::string Chunk(Available, '\0');
            DWORD Read = 0;
            if (!WinHttpReadData(Request, Chunk.data(), Available, &Read) || !Read)
                break;
            Chunk.resize(Read);
            Response += Chunk;
        } while (Available > 0);
    }
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);
    WinHttpCloseHandle(Session);
    return Response;
}

static int iso_http(lua_State* L)
{
    const char* Url = lua_tostring(L, 1);
    const char* Method = lua_tostring(L, 2);
    std::vector<std::pair<std::string, std::string>> Headers;
    std::string Body;
    if (lua_type(L, 3) == LUA_TTABLE)
    {
        lua_pushnil(L);
        while (lua_next(L, 3) != 0)
        {
            if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TSTRING)
                Headers.emplace_back(lua_tostring(L, -2), lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    }
    if (lua_type(L, 4) == LUA_TSTRING)
        Body = lua_tostring(L, 4);
    if (!Url)
    {
        lua_pushnil(L);
        return 1;
    }
    DWORD Status = 0;
    std::string RawHeaders;
    const std::string Result = HttpRequestSync(Url, Method ? Method : "GET", Body, Headers, &Status, &RawHeaders);
    lua_newtable(L);
    lua_pushinteger(L, static_cast<lua_Integer>(Status));
    lua_setfield(L, -2, "Status");
    lua_pushlstring(L, Result.data(), Result.size());
    lua_setfield(L, -2, "Body");
    lua_newtable(L);
    size_t Pos = 0;
    while (Pos < RawHeaders.size())
    {
        const size_t End = RawHeaders.find("\r\n", Pos);
        const std::string Line = RawHeaders.substr(Pos, End == std::string::npos ? std::string::npos : End - Pos);
        Pos = (End == std::string::npos) ? RawHeaders.size() : End + 2;
        const size_t Colon = Line.find(':');
        if (Colon != std::string::npos)
        {
            std::string Key = Line.substr(0, Colon);
            std::string Value = Line.substr(Colon + 1);
            while (!Value.empty() && (Value[0] == ' ' || Value[0] == '\t'))
                Value.erase(Value.begin());
            for (char& C : Key)
                C = static_cast<char>(tolower(static_cast<unsigned char>(C)));
            lua_pushlstring(L, Value.data(), Value.size());
            lua_setfield(L, -2, Key.c_str());
        }
    }
    lua_setfield(L, -2, "Headers");
    return 1;
}

static std::string RandomBytes(size_t Count)
{
    std::string Out(Count, '\0');
    if (Count)
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(Out.data()), static_cast<ULONG>(Count), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return Out;
}

static std::string Hex(const std::string& Data)
{
    static const char* Dig = "0123456789abcdef";
    std::string Out;
    Out.reserve(Data.size() * 2);
    for (unsigned char C : Data)
    {
        Out.push_back(Dig[C >> 4]);
        Out.push_back(Dig[C & 15]);
    }
    return Out;
}

static int iso_random(lua_State* L)
{
    int N = static_cast<int>(luaL_optinteger(L, 1, 4));
    if (N < 0)
        N = 0;
    const std::string Bytes = RandomBytes(static_cast<size_t>(N));
    lua_pushlstring(L, Bytes.data(), Bytes.size());
    return 1;
}

static int iso_hash(lua_State* L)
{
    const char* Data = lua_tostring(L, 1);
    const char* Alg = lua_tostring(L, 2);
    if (!Data || !Alg)
    {
        lua_pushnil(L);
        return 1;
    }
    LPCWSTR HashAlg = BCRYPT_SHA256_ALGORITHM;
    if (_stricmp(Alg, "sha1") == 0)
        HashAlg = BCRYPT_SHA1_ALGORITHM;
    else if (_stricmp(Alg, "md5") == 0)
        HashAlg = BCRYPT_MD5_ALGORITHM;
    BCRYPT_ALG_HANDLE Provider = nullptr;
    BCRYPT_HASH_HANDLE Hash = nullptr;
    std::string Digest;
    if (BCryptOpenAlgorithmProvider(&Provider, HashAlg, nullptr, 0) == 0)
    {
        DWORD ObjSize = 0, DigestSize = 0, Result = 0;
        BCryptGetProperty(Provider, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&ObjSize), sizeof(ObjSize), &Result, 0);
        BCryptGetProperty(Provider, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&DigestSize), sizeof(DigestSize), &Result, 0);
        std::string Obj(ObjSize, '\0');
        Digest.assign(DigestSize, '\0');
        if (BCryptCreateHash(Provider, &Hash, reinterpret_cast<PUCHAR>(Obj.data()), ObjSize, nullptr, 0, 0) == 0)
        {
            BCryptHashData(Hash, reinterpret_cast<PUCHAR>(const_cast<char*>(Data)), static_cast<ULONG>(strlen(Data)), 0);
            BCryptFinishHash(Hash, reinterpret_cast<PUCHAR>(Digest.data()), DigestSize, 0);
            BCryptDestroyHash(Hash);
        }
        BCryptCloseAlgorithmProvider(Provider, 0);
    }
    const std::string HexDigest = Hex(Digest);
    lua_pushlstring(L, HexDigest.data(), HexDigest.size());
    return 1;
}

static int iso_aes(lua_State* L)
{
    const bool Encrypt = lua_toboolean(L, 1) != 0;
    const char* Data = lua_tostring(L, 2);
    const char* Key = lua_tostring(L, 3);
    const size_t DataLen = Data ? strlen(Data) : 0;
    const size_t KeyLen = Key ? strlen(Key) : 0;
    if (!Data || !Key || (KeyLen != 16 && KeyLen != 24 && KeyLen != 32))
    {
        lua_pushnil(L);
        return 1;
    }
    BCRYPT_ALG_HANDLE Provider = nullptr;
    BCRYPT_KEY_HANDLE KeyHandle = nullptr;
    std::string Out;
    if (BCryptOpenAlgorithmProvider(&Provider, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0)
    {
        BCryptSetProperty(Provider, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_ECB)), sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
        DWORD ObjSize = 0, Result = 0;
        BCryptGetProperty(Provider, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&ObjSize), sizeof(ObjSize), &Result, 0);
        std::string Obj(ObjSize, '\0');
        if (BCryptGenerateSymmetricKey(Provider, &KeyHandle, reinterpret_cast<PUCHAR>(Obj.data()), ObjSize, reinterpret_cast<PUCHAR>(const_cast<char*>(Key)), static_cast<ULONG>(KeyLen), 0) == 0)
        {
            if (Encrypt)
            {
                const size_t Padded = ((DataLen + 16) / 16) * 16;
                Out.assign(Padded, '\0');
                DWORD Done = 0;
                BCryptEncrypt(KeyHandle, reinterpret_cast<PUCHAR>(const_cast<char*>(Data)), static_cast<ULONG>(DataLen), nullptr, nullptr, 0, reinterpret_cast<PUCHAR>(Out.data()), static_cast<ULONG>(Out.size()), &Done, 0);
                Out.resize(Done);
            }
            else
            {
                Out.assign(DataLen + 16, '\0');
                DWORD Done = 0;
                BCryptDecrypt(KeyHandle, reinterpret_cast<PUCHAR>(const_cast<char*>(Data)), static_cast<ULONG>(DataLen), nullptr, nullptr, 0, reinterpret_cast<PUCHAR>(Out.data()), static_cast<ULONG>(Out.size()), &Done, BCRYPT_BLOCK_PADDING);
                Out.resize(Done);
            }
            BCryptDestroyKey(KeyHandle);
        }
        BCryptCloseAlgorithmProvider(Provider, 0);
    }
    lua_pushlstring(L, Out.data(), Out.size());
    return 1;
}

static int iso_fs_root(lua_State* L)
{
    const std::string Root = WorkspaceRoot();
    lua_pushlstring(L, Root.data(), Root.size());
    return 1;
}

static int iso_fs_read(lua_State* L)
{
    const char* Path = lua_tostring(L, 1);
    std::string Data;
    if (!Path || !ReadAll(ResolvePath(Path), Data))
    {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, Data.data(), Data.size());
    return 1;
}

static int iso_fs_write(lua_State* L)
{
    const char* Path = lua_tostring(L, 1);
    const char* Data = lua_tostring(L, 2);
    const bool Append = lua_toboolean(L, 3) != 0;
    lua_pushboolean(L, Path && Data && WriteAll(ResolvePath(Path), Data, Append));
    return 1;
}

static int iso_fs_delete(lua_State* L)
{
    const char* Path = lua_tostring(L, 1);
    const bool Folder = lua_toboolean(L, 2) != 0;
    if (!Path)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    const std::string Full = ResolvePath(Path);
    lua_pushboolean(L, Folder ? RemoveDirectoryA(Full.c_str()) : DeleteFileA(Full.c_str()));
    return 1;
}

static int iso_fs_mkdir(lua_State* L)
{
    const char* Path = lua_tostring(L, 1);
    const std::string Full = ResolvePath(Path);
    MakeDirs(Full + "\\");
    lua_pushboolean(L, CreateDirectoryA(Full.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);
    return 1;
}

static int iso_fs_list(lua_State* L)
{
    const char* Path = lua_tostring(L, 1);
    const std::string Full = ResolvePath(Path);
    lua_newtable(L);
    WIN32_FIND_DATAA Data{};
    HANDLE Find = FindFirstFileA((Full + "\\*").c_str(), &Data);
    int Index = 1;
    if (Find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (strcmp(Data.cFileName, ".") == 0 || strcmp(Data.cFileName, "..") == 0)
                continue;
            lua_pushstring(L, Data.cFileName);
            lua_rawseti(L, -2, Index++);
        } while (FindNextFileA(Find, &Data));
        FindClose(Find);
    }
    return 1;
}

static int iso_fs_size(lua_State* L)
{
    const char* Path = lua_tostring(L, 1);
    const std::string Full = ResolvePath(Path);
    WIN32_FILE_ATTRIBUTE_DATA Data{};
    if (!Path || !GetFileAttributesExA(Full.c_str(), GetFileExInfoStandard, &Data))
    {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, static_cast<lua_Number>((static_cast<unsigned long long>(Data.nFileSizeHigh) << 32) | Data.nFileSizeLow));
    return 1;
}

static int iso_fs_isfile(lua_State* L)
{
    const std::string Full = ResolvePath(lua_tostring(L, 1));
    WIN32_FILE_ATTRIBUTE_DATA Data{};
    lua_pushboolean(L, GetFileAttributesExA(Full.c_str(), GetFileExInfoStandard, &Data) && !(Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
    return 1;
}

static int iso_fs_isfolder(lua_State* L)
{
    const std::string Full = ResolvePath(lua_tostring(L, 1));
    WIN32_FILE_ATTRIBUTE_DATA Data{};
    lua_pushboolean(L, GetFileAttributesExA(Full.c_str(), GetFileExInfoStandard, &Data) && (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
    return 1;
}

static int iso_loadstring(lua_State* L)
{
    size_t Len = 0;
    const char* Source = lua_tolstring(L, 1, &Len);
    if (!Source)
    {
        lua_pushnil(L);
        lua_pushstring(L, "loadstring: bad argument");
        return 2;
    }
    Luau::CompileOptions Options;
    Options.optimizationLevel = 1;
    Options.debugLevel = 1;
    std::string Bytecode = Luau::compile(std::string(Source, Len), Options);
    if (Bytecode.empty() || Bytecode[0] == 0)
    {
        lua_pushnil(L);
        lua_pushstring(L, Bytecode.empty() ? "compile error" : Bytecode.c_str() + 1);
        return 2;
    }
    const int Status = luau_load(L, "=loadstring", Bytecode.data(), Bytecode.size(), 0);
    if (Status != 0)
    {
        lua_pushnil(L);
        lua_insert(L, -2);
        return 2;
    }
    return 1;
}

static int iso_getenv(lua_State* L)
{
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    return 1;
}

static int iso_task_wait(lua_State* L)
{
    (void)L;
    return 0;
}

static int iso_task_spawn(lua_State* L)
{
    if (lua_type(L, 1) == LUA_TFUNCTION)
    {
        lua_pushvalue(L, 1);
        if (lua_pcall(L, 0, 0, 0) != 0)
            lua_pop(L, 1);
    }
    return 0;
}

static void RunOneFile(lua_State* L, const std::string& Path)
{
    std::string Source;
    if (!ReadAll(Path, Source) || Source.empty())
        return;
    Luau::CompileOptions Options;
    Options.optimizationLevel = 1;
    Options.debugLevel = 1;
    std::string Bytecode = Luau::compile(Source, Options);
    if (Bytecode.empty() || Bytecode[0] == 0)
    {
        std::string Msg = "prelude compile error in " + Path + ": ";
        Msg += Bytecode.empty() ? "empty" : (Bytecode.c_str() + 1);
        Emit(Msg.c_str(), -1);
        return;
    }
    if (luau_load(L, ("=" + Path).c_str(), Bytecode.data(), Bytecode.size(), 0) != 0)
    {
        const char* Err = lua_tostring(L, -1);
        Emit(Err ? Err : "prelude load error", -1);
        lua_pop(L, 1);
        return;
    }
    if (lua_pcall(L, 0, 0, 0) != 0)
    {
        const char* Err = lua_tostring(L, -1);
        Emit(Err ? Err : "prelude runtime error", -1);
        lua_pop(L, 1);
    }
}

static void RunPrelude(lua_State* L)
{
    const std::string Dir = ModuleDir();
    RunOneFile(L, Dir + "\\prelude.lua");
    const std::string Extra = Dir + "\\prelude.d";
    std::vector<std::string> Files;
    WIN32_FIND_DATAA Data{};
    HANDLE Find = FindFirstFileA((Extra + "\\*.lua").c_str(), &Data);
    if (Find != INVALID_HANDLE_VALUE)
    {
        do
        {
            Files.emplace_back(Data.cFileName);
        } while (FindNextFileA(Find, &Data));
        FindClose(Find);
    }
    std::sort(Files.begin(), Files.end());
    for (const auto& Name : Files)
        RunOneFile(L, Extra + "\\" + Name);
}

extern "C" __declspec(dllexport) void* IsoCreate()
{
    lua_State* L = luaL_newstate();
    if (!L)
        return nullptr;
    luaL_openlibs(L);

    lua_pushcfunction(L, iso_print, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, iso_warn, "warn");
    lua_setglobal(L, "warn");
    lua_pushcfunction(L, iso_loadstring, "loadstring");
    lua_setglobal(L, "loadstring");
    lua_pushcfunction(L, iso_getenv, "getgenv");
    lua_setglobal(L, "getgenv");
    lua_pushcfunction(L, iso_getenv, "getrenv");
    lua_setglobal(L, "getrenv");

    lua_newtable(L);
    lua_pushcfunction(L, iso_task_wait, "wait");
    lua_setfield(L, -2, "wait");
    lua_pushcfunction(L, iso_task_spawn, "spawn");
    lua_setfield(L, -2, "spawn");
    lua_pushcfunction(L, iso_task_spawn, "defer");
    lua_setfield(L, -2, "defer");
    lua_pushcfunction(L, iso_task_spawn, "delay");
    lua_setfield(L, -2, "delay");
    lua_setglobal(L, "task");

    lua_newtable(L);
    lua_pushcfunction(L, iso_http, "request");
    lua_setfield(L, -2, "request");
    lua_setglobal(L, "__iso_http_fn");

    lua_pushcfunction(L, iso_http, "http");
    lua_setglobal(L, "__iso_http");

    lua_pushcfunction(L, iso_fs_root, "root");
    lua_setglobal(L, "__iso_root");

    lua_newtable(L);
    lua_pushcfunction(L, iso_fs_read, "read");
    lua_setfield(L, -2, "read");
    lua_pushcfunction(L, iso_fs_write, "write");
    lua_setfield(L, -2, "write");
    lua_pushcfunction(L, iso_fs_delete, "delete");
    lua_setfield(L, -2, "delete");
    lua_pushcfunction(L, iso_fs_mkdir, "mkdir");
    lua_setfield(L, -2, "mkdir");
    lua_pushcfunction(L, iso_fs_list, "list");
    lua_setfield(L, -2, "list");
    lua_pushcfunction(L, iso_fs_size, "size");
    lua_setfield(L, -2, "size");
    lua_pushcfunction(L, iso_fs_isfile, "isfile");
    lua_setfield(L, -2, "isfile");
    lua_pushcfunction(L, iso_fs_isfolder, "isfolder");
    lua_setfield(L, -2, "isfolder");
    lua_setglobal(L, "__iso_fs");

    lua_pushcfunction(L, iso_hookclosure, "hookclosure");
    lua_setglobal(L, "__iso_hookclosure");

    lua_pushcfunction(L, iso_random, "random");
    lua_setglobal(L, "__iso_random");
    lua_pushcfunction(L, iso_hash, "hash");
    lua_setglobal(L, "__iso_hash");
    lua_pushcfunction(L, iso_aes, "aes");
    lua_setglobal(L, "__iso_aes");

    lua_pushcfunction(L, iso_random, "random");
    lua_setglobal(L, "__iso_randbytes");

    return L;
}

extern "C" __declspec(dllexport) void IsoInit(void* LState)
{
    lua_State* L = static_cast<lua_State*>(LState);
    if (L)
        RunPrelude(L);
}

extern "C" __declspec(dllexport) void IsoSetPrint(void* LState, IsoPrintFn Fn)
{
    (void)LState;
    g_Print = Fn;
}

extern "C" __declspec(dllexport) int IsoRun(void* LState, const char* Code)
{
    lua_State* L = static_cast<lua_State*>(LState);
    if (!L || !Code)
        return -1;
    Luau::CompileOptions Options;
    Options.optimizationLevel = 1;
    Options.debugLevel = 1;
    std::string Bytecode = Luau::compile(std::string(Code), Options);
    if (Bytecode.empty() || Bytecode[0] == 0)
    {
        const char* E = Bytecode.empty() ? "compile error" : Bytecode.c_str() + 1;
        Emit(E, -1);
        return -2;
    }
    int Status = luau_load(L, "=iso", Bytecode.data(), Bytecode.size(), 0);
    if (Status != 0)
    {
        const char* E = lua_tostring(L, -1);
        Emit(E ? E : "load error", -1);
        lua_pop(L, 1);
        return Status;
    }
    Status = lua_pcall(L, 0, 0, 0);
    if (Status != 0)
    {
        const char* E = lua_tostring(L, -1);
        Emit(E ? E : "runtime error", -1);
        lua_pop(L, 1);
    }
    return Status;
}