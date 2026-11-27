#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

typedef void* (*IsoCreateFn)();
typedef void (*IsoSetPrintFn)(void*, void (*)(const char*, int));
typedef int (*IsoRunFn)(void*, const char*);
typedef void (*IsoInitFn)(void*);

static void OnPrint(const char* Text, int Length)
{
    if (Length < 0)
        printf("ERR: %s\n", Text);
    else
        printf("PRINT: %s\n", Text);
}

static std::string ReadFile(const char* Path)
{
    FILE* F = nullptr;
    if (fopen_s(&F, Path, "rb") != 0 || !F)
        return std::string();
    fseek(F, 0, SEEK_END);
    const long Size = ftell(F);
    fseek(F, 0, SEEK_SET);
    std::string Out;
    Out.resize(static_cast<size_t>(Size));
    fread(Out.data(), 1, Out.size(), F);
    fclose(F);
    return Out;
}

int main(int argc, char** argv)
{
    HMODULE D = LoadLibraryA("IsoVM.dll");
    if (!D) { printf("load dll failed %lu\n", GetLastError()); return 1; }
    auto Create = (IsoCreateFn)GetProcAddress(D, "IsoCreate");
    auto SetPrint = (IsoSetPrintFn)GetProcAddress(D, "IsoSetPrint");
    auto Run = (IsoRunFn)GetProcAddress(D, "IsoRun");
    auto Init = (IsoInitFn)GetProcAddress(D, "IsoInit");
    if (!Create || !SetPrint || !Run) { printf("missing exports\n"); return 2; }
    void* L = Create();
    if (!L) { printf("create state failed\n"); return 3; }
    SetPrint(L, OnPrint);
    if (Init) Init(L);
    std::string Code = argc > 1 ? ReadFile(argv[1]) : std::string();
    if (Code.empty())
        Code = "print('ISO_OK')";
    int St = Run(L, Code.c_str());
    printf("status=%d\n", St);
    return 0;
}
