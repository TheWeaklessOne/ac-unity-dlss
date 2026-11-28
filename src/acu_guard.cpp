
// ACUFixes' code caves must sit within 2 GB of ACU.exe because they are reached with rel32 calls. With DLSS and
// its add-ons loaded the address space around the game can be full when a cave is requested. The loader then gets
// memory from anywhere, the rel32 wraps, and the game jumps to a bad address. This add-on keeps a small pool next
// to ACU.exe and hands it out through the import tables of the loader and its plugins.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <reshade.hpp>
#include <cstdio>
#include <cstdint>
#include <cstring>
extern "C" __declspec(dllexport) const char *NAME = "ACU Loader Guard";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Keeps ACUFixes code caves within reach of ACU.exe";
static FILE *g_f;
// Page 0 stays reserved, so freeing the first cave cannot free the whole pool.
static uint8_t *g_pool; static SIZE_T g_used = 0x1000; static const SIZE_T POOL = 4 << 20;
static SRWLOCK g_lock = SRWLOCK_INIT;
static const uintptr_t IMG = 0x140000000, REACH = 0x7F000000;
static void logf(const char *fmt, uintptr_t a, uintptr_t b) { if (g_f) { SYSTEMTIME t; GetLocalTime(&t); fprintf(g_f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds); fprintf(g_f, fmt, a, b); fputc('\n', g_f); fflush(g_f); } }
static LPVOID WINAPI va(LPVOID addr, SIZE_T size, DWORD type, DWORD prot) {
	if (prot == PAGE_EXECUTE_READWRITE && (type & MEM_COMMIT) && g_pool) {
		uintptr_t a = (uintptr_t)addr;
		if (!a || a > IMG + REACH || a + REACH < IMG) {
			AcquireSRWLockExclusive(&g_lock);
			SIZE_T off = (g_used + 0xFFF) & ~SIZE_T(0xFFF); LPVOID r = nullptr;
			if (off + size <= POOL) { r = g_pool + off; g_used = off + size; }
			ReleaseSRWLockExclusive(&g_lock);
			logf("pool cave %llx (requested %llx)", (uintptr_t)r, a);
			if (r) return r;
		}
	}
	return VirtualAlloc(addr, size, type, prot);
}
static bool patch_iat(HMODULE m) {
	auto *b = (uint8_t *)m; auto *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
	auto &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]; bool done = false;
	if (!dir.VirtualAddress) return false;
	for (auto *d = (IMAGE_IMPORT_DESCRIPTOR *)(b + dir.VirtualAddress); d->Name; ++d) {
		if (!d->OriginalFirstThunk) continue;
		auto *o = (IMAGE_THUNK_DATA *)(b + d->OriginalFirstThunk); auto *f = (IMAGE_THUNK_DATA *)(b + d->FirstThunk);
		for (; o->u1.AddressOfData; ++o, ++f) {
			if (IMAGE_SNAP_BY_ORDINAL(o->u1.Ordinal)) continue;
			auto *n = (IMAGE_IMPORT_BY_NAME *)(b + o->u1.AddressOfData);
			if (!strcmp((char *)n->Name, "VirtualAlloc")) {
				done = true;
				if (f->u1.Function == (ULONGLONG)va) continue;
				DWORD p; VirtualProtect(&f->u1.Function, 8, PAGE_READWRITE, &p);
				f->u1.Function = (ULONGLONG)va; VirtualProtect(&f->u1.Function, 8, p, &p);
			}
		}
	}
	return done;
}
static DWORD WINAPI guard(void *) {
	static const wchar_t *names[] = {L"ACUFixes-PluginLoader.dll", L"AssetOverrides.dll", L"ACUFixes.dll", L"acu_patches_plugin.dll"};
	bool seen[4] = {}; uint8_t *site = (uint8_t *)0x142305D7F; bool logged = false;
	for (ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < 600000; Sleep(1)) {
		// Repeated: the loader may fill a table after the first look at it.
		for (int i = 0; i < 4; ++i) if (HMODULE m = GetModuleHandleW(names[i])) { const bool ok = patch_iat(m); if (!seen[i]) { seen[i] = true; logf("import table patched: %llu for module %llx", ok, (uintptr_t)m); } }
		MEMORY_BASIC_INFORMATION mi{};
		if (!logged && VirtualQuery(site, &mi, sizeof mi) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && site[0] == 0xE8) {
			logged = true; logf("present site -> %llx (%llx)", (uintptr_t)site + 5 + *(int32_t *)(site + 1), 0);
		}
	}
	return 0;
}
BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
	if (reason == DLL_PROCESS_ATTACH) {
		if (!reshade::register_addon(mod)) return FALSE;
		HMODULE self; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&va), &self); // the import tables keep pointing here
		g_f = _fsopen("acu-guard.log", "w", 0x40);
		MEMORY_BASIC_INFORMATION mi; uintptr_t b = IMG;
		while (b < IMG + REACH && VirtualQuery((void *)b, &mi, sizeof mi)) {
			uintptr_t s = (uintptr_t)mi.BaseAddress, a = (s + 0xFFFF) & ~uintptr_t(0xFFFF);
			if (mi.State == MEM_FREE && a + POOL <= s + mi.RegionSize) { g_pool = (uint8_t *)VirtualAlloc((void *)a, POOL, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE); if (g_pool) break; }
			b = s + mi.RegionSize;
		}
		logf("pool at %llx (%llx)", (uintptr_t)g_pool, POOL);
		CloseHandle(CreateThread(nullptr, 0, guard, nullptr, 0, nullptr));
	}
	return TRUE;
}

