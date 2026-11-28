// ACU hook: runs the DLSS feed on the graded, UI-free frame instead of the game's TAA and sharpen.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <reshade.hpp>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "dxbc_patch.h"

using namespace reshade::api;

extern "C" __declspec(dllexport) const char *NAME = "ACU Hook";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Feeds DLSS from the point of the game's TAA with exact camera motion.";

namespace {
struct Mat { double m[4][4]; };
Mat mul(const Mat &a, const Mat &b) {
	Mat r{};
	for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) for (int k = 0; k < 4; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j];
	return r;
}
bool invert(const Mat &in, Mat &out) {
	double a[4][8];
	for (int i = 0; i < 4; ++i) { for (int j = 0; j < 4; ++j) { a[i][j] = in.m[i][j]; a[i][j + 4] = i == j; } }
	for (int c = 0; c < 4; ++c) {
		int p = c; for (int r = c + 1; r < 4; ++r) if (fabs(a[r][c]) > fabs(a[p][c])) p = r;
		if (fabs(a[p][c]) < 1e-14) return false;
		if (p != c) for (int j = 0; j < 8; ++j) std::swap(a[p][j], a[c][j]);
		const double d = a[c][c]; for (int j = 0; j < 8; ++j) a[c][j] /= d;
		for (int r = 0; r < 4; ++r) if (r != c) { const double f = a[r][c]; for (int j = 0; j < 8; ++j) a[r][j] -= f * a[c][j]; }
	}
	for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) out.m[i][j] = a[i][j + 4];
	return true;
}
Mat rows(const float *f) { Mat r; for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) r.m[i][j] = f[i * 4 + j]; return r; }

constexpr uint32_t k_taa[] = {0x14b4e591u, 0x1b799830u, 0x2a45be96u, 0x48f1ac4eu, 0x83cef57cu, 0xb2c548f9u, 0xc3b53fc5u, 0xd37ad5ebu};
constexpr uint32_t k_sharpen = 0x21f6baaau;

std::mutex g_mutex;
std::vector<uint64_t> g_taa_pipes;
uint64_t g_sharpen_pipe = 0;
effect_runtime *g_rt = nullptr;
command_list *g_imm = nullptr;
ID3DDeviceContextState *g_state = nullptr;
device *g_main_device = nullptr;
float g_lodbias = 0.0f;
volatile LONG *g_done = nullptr;
uint32_t g_taa_present = 0, g_no_frame = 0;
format g_out_format = format::unknown;
std::atomic<bool> g_taa_bound{false}, g_sharpen_bound{false};
uint64_t g_rtv0 = 0;
std::atomic<uint64_t> g_motion_res{0}, g_depth_res{0};
resource_view g_depth_srv{0};
uint64_t g_depth_srv_res = 0;
effect_uniform_variable g_u[7] = {};
effect_technique g_tech = {0};
bool g_bound = false;
volatile float *g_jit = nullptr;
volatile LONG *g_armed = nullptr, *g_reset = nullptr;
uint64_t g_output_res = 0;
uint32_t g_frame = 0, g_logged = 0, g_vel_tries = 0;
FILE *g_log = nullptr;
std::string g_root;

struct Config { int enabled = 1; int sharpen = 1; float mask = 0.0f; float jx = -1.0f, jy = -1.0f; int jitter = 2; int phases = 16; int vel = 1; int debug = 0; } g_cfg;

// Camera of the frame being built and of the one before it.
struct Cam { Mat view, proj; float jx = 0, jy = 0; float eye[3] = {}, dir[3] = {}; bool valid = false; };
Cam g_last;
std::atomic<uint64_t> g_cb2{0};
float g_cb2_data[152] = {};
uint32_t g_width = 0, g_height = 0;

void logf(const char *fmt, ...) {
	if (!g_log) return;
	char b[512]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof(b), fmt, a); va_end(a);
	fprintf(g_log, "%u: %s\n", g_frame, b); fflush(g_log);
}
uint32_t fnv(const void *data, size_t n) {
	uint32_t h = 2166136261u; const auto *p = static_cast<const uint8_t *>(data);
	for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 16777619u; }
	return h;
}
std::string root_dir() {
	wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
	char u[MAX_PATH * 3]; WideCharToMultiByte(CP_UTF8, 0, p, -1, u, sizeof(u), nullptr, nullptr);
	std::string s(u); return s.substr(0, s.find_last_of("\\/") + 1);
}
std::wstring wide(const std::string &s) { wchar_t b[MAX_PATH * 2]; MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, b, MAX_PATH * 2); return b; }
void read_config() {
	FILE *f = _wfopen(wide(g_root + "acu-hook.cfg").c_str(), L"r");
	if (!f) return;
	char l[128];
	while (fgets(l, sizeof(l), f)) {
		int i; float v;
		if (sscanf(l, "enabled=%d", &i) == 1) g_cfg.enabled = i;
		else if (sscanf(l, "sharpen=%d", &i) == 1) g_cfg.sharpen = i;
		else if (sscanf(l, "jitter=%d", &i) == 1) g_cfg.jitter = i;
		else if (sscanf(l, "phases=%d", &i) == 1) g_cfg.phases = i > 0 ? i : 1;
		else if (sscanf(l, "vel=%d", &i) == 1) g_cfg.vel = i;
		else if (sscanf(l, "debug=%d", &i) == 1) g_cfg.debug = i;
		else if (sscanf(l, "mask=%f", &v) == 1) g_cfg.mask = v;
		else if (sscanf(l, "jx=%f", &v) == 1) g_cfg.jx = v;
		else if (sscanf(l, "jy=%f", &v) == 1) g_cfg.jy = v;
		else if (sscanf(l, "lodbias=%f", &v) == 1) g_lodbias = v;
	}
	fclose(f);
}
bool find_feed() {
	if (g_armed) return true;
	HMODULE m = GetModuleHandleW(L"dlss5-feed.addon64");
	if (!m) return false;
	g_jit = reinterpret_cast<volatile float *>(GetProcAddress(m, "acu_jitter"));
	g_armed = reinterpret_cast<volatile LONG *>(GetProcAddress(m, "acu_armed"));
	g_reset = reinterpret_cast<volatile LONG *>(GetProcAddress(m, "acu_reset"));
	g_done = reinterpret_cast<volatile LONG *>(GetProcAddress(m, "acu_delivered"));
	logf("feed exports jitter=%p armed=%p reset=%p", g_jit, g_armed, g_reset);
	return g_jit && g_armed && g_reset;
}
std::atomic<uint32_t> g_presents{0};
#include "acu_vel.inl"
void on_init_pipeline(device *dev, pipeline_layout, uint32_t count, const pipeline_subobject *objs, pipeline p) {
	for (uint32_t i = 0; i < count; ++i) {
		const auto *d = static_cast<const shader_desc *>(objs[i].data);
		if (objs[i].type == pipeline_subobject_type::vertex_shader && d && d->code && d->code_size) { const uint32_t vh = fnv(d->code, d->code_size); std::lock_guard<std::mutex> l(g_vel_m); g_vs_hash[p.handle] = vh; }
		if (objs[i].type == pipeline_subobject_type::vertex_shader && d && d->code && d->code_size && dxbc::is_skinned_vs(d->code, d->code_size)) {
			std::vector<uint8_t> o; uint32_t reg = 0;
			if (dxbc::patch_vs(d->code, d->code_size, o, reg)) {
				auto *sv = new SkinVS{nullptr, reg};
				const HRESULT hr = reinterpret_cast<ID3D11Device *>(dev->get_native())->CreateVertexShader(o.data(), o.size(), nullptr, &sv->patched);
				if (SUCCEEDED(hr)) skin_set(p.handle, sv); else { logf("vs create %08x", (unsigned)hr); delete sv; }
			} else logf("vs patch failed");
		}
		if (objs[i].type != pipeline_subobject_type::pixel_shader) continue;
		if (!d || !d->code || !d->code_size) continue;
		{
			const uint8_t *c = static_cast<const uint8_t *>(d->code);
			std::lock_guard<std::mutex> l(g_vel_m);
			g_ps_code[p.handle].assign(c, c + d->code_size);
		}
		const uint32_t h = fnv(d->code, d->code_size);
		for (uint32_t t : k_taa) if (t == h) { std::lock_guard<std::mutex> l(g_mutex); g_taa_pipes.push_back(p.handle); }
		if (h == k_sharpen) g_sharpen_pipe = p.handle;
	}
}
void on_destroy_pipeline(device *, pipeline p) {
	if (skin_find(p.handle)) skin_set(p.handle, nullptr);
}
void on_bind_pipeline(command_list *cmd, pipeline_stage stages, pipeline p) {
	{
		ListState &s = list_state(cmd);
		if ((stages & pipeline_stage::vertex_shader) != 0) { s.vs_h = p.handle; s.vs = p.handle ? skin_find(p.handle) : nullptr; }
		if ((stages & pipeline_stage::pixel_shader) != 0) s.ps_h = p.handle;
		if ((stages & pipeline_stage::hull_shader) != 0) s.hs = p.handle;
	}
	if (cmd != g_imm || (stages & pipeline_stage::pixel_shader) == 0) return;
	bool taa = false;
	for (uint64_t h : g_taa_pipes) if (h == p.handle) { taa = true; break; }
	g_taa_bound = taa;
	g_sharpen_bound = p.handle == g_sharpen_pipe && p.handle != 0;
}
void on_bind_rt(command_list *cmd, uint32_t count, const resource_view *rtvs, resource_view dsv) {
	if (cmd == g_imm) g_rtv0 = count ? rtvs[0].handle : 0;
	device *dev = cmd->get_device();
	{
		ListState &s = list_state(cmd);
		s.rt5 = false;
		s.main = dsv.handle != 0 && dev->get_resource_from_view(dsv).handle == g_depth_res.load(std::memory_order_relaxed);
	}
	if (count == 0 || rtvs[0].handle == 0 || dsv.handle == 0) return;
	const resource r = dev->get_resource_from_view(rtvs[0]);
	if (r.handle == 0) return;
	const resource_desc d = dev->get_resource_desc(r);
	if (d.type != resource_type::texture_2d || d.texture.format != format::r10g10b10a2_unorm || d.texture.width != g_width || d.texture.samples != 1) return;
	g_motion_res = r.handle;
	const uint64_t dr = dev->get_resource_from_view(dsv).handle;
	if (dr != g_depth_res.load()) { g_depth_res = dr; logf("depth target r%llx", (unsigned long long)dr); }
}
void on_push(command_list *cmd, shader_stage stages, pipeline_layout, uint32_t, const descriptor_table_update &u) {
	if ((u.type == descriptor_type::shader_resource_view || u.type == descriptor_type::buffer_shader_resource_view) && (stages & shader_stage::vertex) != 0 && !g_t19.load(std::memory_order_relaxed) && u.binding <= 19 && u.binding + u.count > 19) {
		device *dev = cmd->get_device();
		const resource_view sv = static_cast<const resource_view *>(u.descriptors)[19 - u.binding];
		const resource r = sv.handle ? dev->get_resource_from_view(sv) : resource{0};
		if (r.handle) { const resource_desc d = dev->get_resource_desc(r); if (d.type == resource_type::buffer && d.buffer.size == k_t19_size) { g_t19 = r.handle; logf("instance buffer r%llx", (unsigned long long)r.handle); } }
	}
	if (cmd != g_imm || u.type != descriptor_type::constant_buffer || (stages & shader_stage::pixel) == 0) return;
	for (uint32_t i = 0; i < u.count; ++i)
		if (u.binding + i == 2) g_cb2 = static_cast<const buffer_range *>(u.descriptors)[i].buffer.handle;
}
struct MapSlot { uint64_t res; float *ptr; };
thread_local MapSlot t_maps[6] = {};
thread_local MapSlot t_maps16[4] = {};
struct PhaseEntry { uint32_t hash; uint32_t phase; uint32_t present; };
std::mutex g_phase_mutex;
PhaseEntry g_hist[4] = {};
uint32_t g_hist_i = 0, g_phase = 0;
std::atomic<uint32_t> g_patched{0}, g_updates608{0};
float halton(uint32_t i, uint32_t base) {
	float f = 1.0f, r = 0.0f;
	while (i > 0) { f /= base; r += f * (i % base); i /= base; }
	return r;
}
uint32_t phase_for(uint32_t h) {
	const uint32_t now = g_presents.load(std::memory_order_relaxed);
	std::lock_guard<std::mutex> l(g_phase_mutex);
	for (const PhaseEntry &e : g_hist) if (e.hash == h && now - e.present <= 1) return e.phase;
	++g_phase;
	g_hist[g_hist_i++ % 4] = {h, g_phase, now};
	return g_phase;
}
std::atomic<float> g_main_aspect{0.0f};
void patch_camera(float *f) {
	if (g_cfg.jitter != 2 || !g_cfg.enabled) return;
	float *p = f + 10 * 4;
	if (p[3 * 4 + 2] != -1.0f || p[3 * 4 + 3] != 0.0f || p[0] <= 0.0f) return;
	const float oc = p[0 * 4 + 2], od = p[1 * 4 + 2];
	if (oc == 0.0f && od == 0.0f) return; // same camera after TAA, unjittered on purpose
	// The main camera has the screen's aspect, or the letterboxed one the TAA pass saw last frame.
	const float aspect = p[1 * 4 + 1] / p[0];
	if (fabsf(aspect - static_cast<float>(g_width) / static_cast<float>(g_height ? g_height : 1)) > 0.05f && fabsf(aspect - g_main_aspect.load(std::memory_order_relaxed)) > 0.01f) return;
	uint32_t h = fnv(f + 6 * 4, 64);
	h = (h ^ fnv(&oc, 4)) * 16777619u;
	h = (h ^ fnv(&od, 4)) * 16777619u;
	const uint32_t idx = phase_for(h) % static_cast<uint32_t>(g_cfg.phases) + 1;
	const float jx = halton(idx, 2) - 0.5f, jy = halton(idx, 3) - 0.5f;
	const float nc = 2.0f * jx / g_width, nd = -2.0f * jy / g_height;
	const float dc = nc - oc, dd = nd - od;
	p[0 * 4 + 2] = nc; p[1 * 4 + 2] = nd;
	const float *v2 = f + 8 * 4;
	for (int j = 0; j < 4; ++j) { f[14 * 4 + j] += dc * v2[j]; f[15 * 4 + j] += dd * v2[j]; }
	for (int j = 0; j < 3; ++j) { f[18 * 4 + j] += dc * v2[j]; f[19 * 4 + j] += dd * v2[j]; }
	const float a = p[0], b = p[1 * 4 + 1];
	f[23 * 4 + 3] += dc / a; f[24 * 4 + 3] += dd / b;
	const float *vi = f + 2 * 4;
	for (int r = 0; r < 3; ++r) f[(27 + r) * 4 + 3] += vi[r * 4 + 0] * dc / a + vi[r * 4 + 1] * dd / b;
	g_patched.fetch_add(1, std::memory_order_relaxed);
}
void on_map(device *dev, resource r, uint64_t off, uint64_t, map_access access, void **data) {
	if (access == map_access::read_only || off != 0 || !data || !*data) return;
	const resource_desc d = dev->get_resource_desc(r);
	if (d.type != resource_type::buffer) return;
	if (d.buffer.size == 16) { for (MapSlot &s : t_maps16) if (s.res == 0) { s.res = r.handle; s.ptr = static_cast<float *>(*data); break; } return; }
	if (d.buffer.size != 608) return;
	for (MapSlot &s : t_maps) if (s.res == 0) { s.res = r.handle; s.ptr = static_cast<float *>(*data); break; }
}
void on_unmap(device *, resource r) {
	for (MapSlot &s : t_maps16) if (s.res == r.handle) {
		uint32_t v[4]; memcpy(v, s.ptr, 16); s.res = 0; s.ptr = nullptr;
		std::lock_guard<std::mutex> l(g_vel_m);
		g_cb9_values[r.handle] = v[1];
		return;
	}
	for (MapSlot &s : t_maps) if (s.res == r.handle) {
		float *f = s.ptr; s.res = 0; s.ptr = nullptr;
		patch_camera(f);
		if (r.handle == g_cb2.load(std::memory_order_relaxed)) memcpy(g_cb2_data, f, sizeof(g_cb2_data));
		break;
	}
}
bool on_update(device *, const void *data, resource r, uint64_t off, uint64_t size) {
	if (size == sizeof(g_cb2_data)) g_updates608.fetch_add(1, std::memory_order_relaxed);
	if (r.handle == g_cb2.load(std::memory_order_relaxed) && off == 0 && size >= sizeof(g_cb2_data)) memcpy(g_cb2_data, data, sizeof(g_cb2_data));
	return false;
}
bool read_camera(Cam &c) {
	const float *f = g_cb2_data;
	const float *p = f + 10 * 4;
	if (p[3 * 4 + 2] != -1.0f || p[3 * 4 + 3] != 0.0f || p[0] <= 0.0f) return false;
	g_main_aspect.store(p[1 * 4 + 1] / p[0], std::memory_order_relaxed);
	c.view = rows(f + 6 * 4);
	Mat pr = rows(p);
	c.jx = p[0 * 4 + 2] * 0.5f * g_width;
	c.jy = -p[1 * 4 + 2] * 0.5f * g_height;
	pr.m[0][2] = 0.0; pr.m[1][2] = 0.0;
	c.proj = pr;
	memcpy(c.eye, f, 12);
	memcpy(c.dir, f + 4, 12);
	c.valid = true;
	return true;
}
struct MotionView { uint64_t res; resource_view srv; };
MotionView g_mviews[2] = {};
uint64_t g_bound_motion = 0;
bool g_vel_bound = false;
bool ensure_views(device *dev) {
	const uint64_t dr = g_depth_res.load();
	if (!dr) return false;
	if (dr != g_depth_srv_res) {
		if (g_depth_srv.handle) dev->destroy_resource_view(g_depth_srv);
		g_depth_srv = {0};
		if (!dev->create_resource_view(resource{dr}, resource_usage::shader_resource, resource_view_desc(format::r32_float_x8_uint), &g_depth_srv)) { logf("depth view failed"); return false; }
		g_depth_srv_res = dr; g_bound = false;
	}
	return true;
}
resource_view motion_view(device *dev, uint64_t res) {
	for (MotionView &m : g_mviews) if (m.res == res) return m.srv;
	for (MotionView &m : g_mviews) if (m.res == 0) {
		if (dev->create_resource_view(resource{res}, resource_usage::shader_resource, resource_view_desc(format::r10g10b10a2_unorm), &m.srv)) { m.res = res; return m.srv; }
		break;
	}
	return resource_view{0};
}
void set_uniforms(effect_runtime *rt) {
	static const char *names[7] = {"ACU_M0", "ACU_M1", "ACU_M2", "ACU_M3", "ACU_Mask", "ACU_Jit", "ACU_Vel"};
	for (int i = 0; i < 7; ++i) if (g_u[i].handle == 0) g_u[i] = rt->find_uniform_variable("DLSS5_Feed.fx", names[i]);
	Mat m{}; for (int i = 0; i < 4; ++i) m.m[i][i] = 1.0;
	Cam cur;
	if (!read_camera(cur)) {
		if (g_logged < 40) { ++g_logged; logf("no camera in cb2"); }
		for (int i = 0; i < 4; ++i) { const float v[4] = {(float)m.m[i][0], (float)m.m[i][1], (float)m.m[i][2], (float)m.m[i][3]}; if (g_u[i].handle) rt->set_uniform_value_float(g_u[i], v, 4); }
		if (g_jit) { g_jit[0] = 0.0f; g_jit[1] = 0.0f; }
		if (g_reset) *g_reset = 1;
		g_last.valid = false;
		return;
	}
	const Cam last = g_last;
	if (cur.valid && last.valid) {
		Mat iv, ip;
		if (invert(cur.view, iv) && invert(cur.proj, ip)) m = mul(mul(mul(last.proj, last.view), iv), ip);
		const float dx = cur.eye[0] - last.eye[0], dy = cur.eye[1] - last.eye[1], dz = cur.eye[2] - last.eye[2];
		const float dd = cur.dir[0] * last.dir[0] + cur.dir[1] * last.dir[1] + cur.dir[2] * last.dir[2];
		const float ll = sqrtf((cur.dir[0] * cur.dir[0] + cur.dir[1] * cur.dir[1] + cur.dir[2] * cur.dir[2]) * (last.dir[0] * last.dir[0] + last.dir[1] * last.dir[1] + last.dir[2] * last.dir[2]));
		// A cut moves the camera far, or swings it further in one frame than a player can.
		if ((dx * dx + dy * dy + dz * dz > 16.0f || (ll > 0.0f && dd < 0.87f * ll)) && g_reset) { *g_reset = 1; logf("camera cut"); }
	}
	for (int i = 0; i < 4; ++i) {
		const float v[4] = {(float)m.m[i][0], (float)m.m[i][1], (float)m.m[i][2], (float)m.m[i][3]};
		if (g_u[i].handle) rt->set_uniform_value_float(g_u[i], v, 4);
	}
	if (g_u[4].handle) rt->set_uniform_value_float(g_u[4], &g_cfg.mask, 1);
	if (g_jit) { g_jit[0] = g_cfg.jitter ? cur.jx * g_cfg.jx : 0.0f; g_jit[1] = g_cfg.jitter ? cur.jy * g_cfg.jy : 0.0f; }
	if (g_jit && g_u[5].handle) { const float j[2] = {g_jit[0], g_jit[1]}; rt->set_uniform_value_float(g_u[5], j, 2); }
	if (g_u[6].handle) { const float on = g_vel_on.load() ? 1.0f : 0.0f; rt->set_uniform_value_float(g_u[6], &on, 1); }
	memcpy(g_pass, g_cb2_data, 608); g_pass_valid = true;
	g_last = cur;
	if (g_logged < 40) { ++g_logged; logf("jitter %.4f %.4f eye %.3f %.3f %.3f m00 %.6f m03 %.6f", cur.jx, cur.jy, cur.eye[0], cur.eye[1], cur.eye[2], m.m[0][0], m.m[0][3]); }
}
void run_feed(command_list *cmd) {
	effect_runtime *rt = g_rt;
	device *dev = cmd->get_device();
	auto *ctx = reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native());
	ID3D11DeviceContext1 *ctx1 = nullptr;
	ctx->QueryInterface(IID_PPV_ARGS(&ctx1));
	if (!g_state && ctx1) {
		ID3D11Device *d0 = reinterpret_cast<ID3D11Device *>(dev->get_native());
		ID3D11Device1 *d1 = nullptr;
		if (SUCCEEDED(d0->QueryInterface(IID_PPV_ARGS(&d1)))) {
			const D3D_FEATURE_LEVEL fl = d0->GetFeatureLevel();
			D3D_FEATURE_LEVEL chosen{};
			const HRESULT hr = d1->CreateDeviceContextState(0, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), &chosen, &g_state);
			logf("context state 0x%08x level %x", (unsigned)hr, (unsigned)chosen);
			d1->Release();
		}
	}
	if (!g_bound) {
		rt->update_texture_bindings("ACU_DEPTH", g_depth_srv, g_depth_srv);
		g_bound = true; g_bound_motion = 0; g_vel_bound = false;
		logf("bound depth view %llx", (unsigned long long)g_depth_srv.handle);
	}
	{
		const uint64_t mr = g_motion_res.load();
		if (mr && mr != g_bound_motion) {
			const resource_view v = motion_view(dev, mr);
			if (v.handle) { rt->update_texture_bindings("ACU_MOTION", v, v); g_bound_motion = mr; }
		}
	}
	if (g_vel_srv && !g_vel_bound) {
		const resource_view v{reinterpret_cast<uint64_t>(g_vel_srv)};
		rt->update_texture_bindings("ACU_VEL", v, v);
		g_vel_bound = true;
	}
	if (g_tech.handle == 0) g_tech = rt->find_technique("DLSS5_Feed.fx", "DLSS5_Feed");
	if (g_tech.handle != 0 && !rt->get_technique_state(g_tech)) { rt->set_technique_state(g_tech, true); logf("enabled DLSS5_Feed"); }
	set_uniforms(rt);
	if (g_cfg.debug && g_vel_ready.load() && GetFileAttributesW(wide(g_root + "acu_vel.trigger").c_str()) != INVALID_FILE_ATTRIBUTES) {
		DeleteFileW(wide(g_root + "acu_vel.trigger").c_str());
		vel_dump(ctx, reinterpret_cast<ID3D11Device *>(dev->get_native()));
	}
	ID3DDeviceContextState *old = nullptr;
	if (ctx1 && g_state) ctx1->SwapDeviceContextState(g_state, &old);
	*g_armed = 1;
	rt->render_effects(cmd, resource_view{g_rtv0}, resource_view{0});
	*g_armed = 0;
	if (ctx1 && old) { ctx1->SwapDeviceContextState(old, nullptr); old->Release(); }
	if (ctx1) ctx1->Release();
}
bool on_draw_indexed(command_list *cmd, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) {
	if (g_stat_on.load(std::memory_order_relaxed)) { ListState &s = list_state(cmd); if (s.main) stat_note(cmd, s, 2); }
	return false;
}
bool on_draw(command_list *cmd, uint32_t, uint32_t, uint32_t, uint32_t) {
	if (g_stat_on.load(std::memory_order_relaxed)) { ListState &s = list_state(cmd); if (s.main) stat_note(cmd, s, 1); }
	if (cmd != g_imm) return false;
	if (g_taa_bound.load(std::memory_order_relaxed)) {
		g_taa_bound = false;
		if (!g_cfg.enabled || !g_rt || !find_feed() || !ensure_views(cmd->get_device())) return false;
		device *dev = cmd->get_device();
		g_output_res = dev->get_resource_from_view(resource_view{g_rtv0}).handle;
		// A gap means menus or a pause: the old history no longer matches what is on screen.
		const uint32_t now = g_presents.load(std::memory_order_relaxed);
		if (g_taa_present && now - g_taa_present > 1) { g_last.valid = false; if (g_reset) *g_reset = 1; }
		g_taa_present = now;
		const format out = dev->get_resource_desc(resource{g_output_res}).texture.format;
		if (out != g_out_format) { g_out_format = out; logf("TAA target format %u", static_cast<uint32_t>(out)); }
		const LONG before = g_done ? *g_done : 0;
		run_feed(cmd);
		// Without a DLSS frame the game's own TAA has to run, or the jittered frame goes out unresolved.
		if (g_done && *g_done == before) { if (++g_no_frame <= 20) logf("no DLSS frame, game TAA runs (%u)", g_no_frame); return false; }
		return true;
	}
	if (g_sharpen_bound.load(std::memory_order_relaxed)) {
		g_sharpen_bound = false;
		if (!g_cfg.enabled || g_cfg.sharpen || !g_output_res) return false;
		device *dev = cmd->get_device();
		const resource dst = dev->get_resource_from_view(resource_view{g_rtv0});
		if (dst.handle == 0 || dst.handle == g_output_res) return false;
		cmd->copy_resource(resource{g_output_res}, dst);
		return true;
	}
	return false;
}
bool on_indirect(command_list *cmd, indirect_command type, resource buffer, uint64_t off, uint32_t n, uint32_t) {
	if (g_stat_on.load(std::memory_order_relaxed) && type != indirect_command::dispatch) { ListState &s0 = list_state(cmd); if (s0.main) stat_note(cmd, s0, 4); }
	if (type != indirect_command::draw_indexed || n != 1 || !g_vel_on.load(std::memory_order_relaxed)) return false;
	ListState &s = list_state(cmd);
	if (!s.vs || !s.main || !s.ps_h || !s.vs->patched || s.hs) return false;
	return vel_draw(cmd, s, buffer, off);
}
void on_present(command_queue *, swapchain *sc, const rect *, const rect *, uint32_t, const rect *) {
	++g_frame;
	if (g_width == 0) {
		const resource_desc d = sc->get_device()->get_resource_desc(sc->get_current_back_buffer());
		g_width = d.texture.width; g_height = d.texture.height;
	}
	g_presents.fetch_add(1, std::memory_order_relaxed);
	if (g_armed == nullptr) find_feed();
	if (g_armed && *g_armed < 0) *g_armed = 0;
	if (g_stat_on.load()) { stat_write(); g_stat_on = 0; }
	if (g_frame % 60 == 0) {
		read_config();
		if (g_cfg.debug && GetFileAttributesW(wide(g_root + "acu_stat.trigger").c_str()) != INVALID_FILE_ATTRIBUTES) { DeleteFileW(wide(g_root + "acu_stat.trigger").c_str()); g_stat_on = 1; }
	}
	if (g_imm) {
		auto *ctx = reinterpret_cast<ID3D11DeviceContext *>(g_imm->get_native());
		if (!g_vel_ready.load() && g_t19.load() && g_width && g_vel_tries < 3) {
			++g_vel_tries;
			g_vel_ready = vel_init(reinterpret_cast<ID3D11Device *>(sc->get_device()->get_native()));
		}
		if (g_vel_ready.load()) { vel_frame_end(ctx); g_vel_on = g_cfg.vel != 0 && g_cfg.enabled != 0; }
	}
	if (g_frame % 1200 == 600) logf("patched %u updates608 %u skin %u gathers %u psfail %u", g_patched.load(), g_updates608.load(), g_skin_draws.load(), g_gathers.load(), g_ps_fail.load());
}
void on_init_runtime(effect_runtime *rt) {
	g_rt = rt;
	g_imm = rt->get_command_queue()->get_immediate_command_list();
	g_main_device = rt->get_device();
	const resource_desc d = rt->get_device()->get_resource_desc(rt->get_current_back_buffer());
	g_width = d.texture.width; g_height = d.texture.height;
	g_bound = false; memset(g_u, 0, sizeof(g_u));
	logf("runtime %p immediate %p %ux%u", rt, g_imm, g_width, g_height);
	if (g_vel_tex) {
		D3D11_TEXTURE2D_DESC td{}; g_vel_tex->GetDesc(&td);
		if (td.Width != g_width || td.Height != g_height) vel_target(reinterpret_cast<ID3D11Device *>(rt->get_device()->get_native()));
	}
}
void on_destroy_runtime(effect_runtime *rt) {
	if (rt == g_rt) { g_rt = nullptr; g_bound = false; g_tech = {0}; memset(g_u, 0, sizeof(g_u)); }
}
void on_reloaded(effect_runtime *) { g_bound = false; g_vel_bound = false; g_tech = {0}; memset(g_u, 0, sizeof(g_u)); logf("effects reloaded"); }
void on_destroy_device(device *d) { if (d == g_main_device && g_state) { g_state->Release(); g_state = nullptr; } }
// DLSS accumulates sub-pixel detail, so textures may use sharper mips than a single frame could afford.
bool on_create_sampler(device *, sampler_desc &d) {
	if (g_lodbias == 0.0f || d.address_u != texture_address_mode::wrap || d.address_v != texture_address_mode::wrap) return false;
	if (d.filter != filter_mode::anisotropic && d.filter != filter_mode::min_mag_mip_linear) return false;
	d.mip_lod_bias += g_lodbias;
	return true;
}
} // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
	if (reason == DLL_PROCESS_ATTACH) {
		if (!reshade::register_addon(mod)) return FALSE;
		g_root = root_dir();
		g_log = _wfopen(wide(g_root + "acu-hook.log").c_str(), L"w");
		read_config();
		reshade::register_event<reshade::addon_event::create_sampler>(on_create_sampler);
		reshade::register_event<reshade::addon_event::init_pipeline>(on_init_pipeline);
		reshade::register_event<reshade::addon_event::destroy_pipeline>(on_destroy_pipeline);
		reshade::register_event<reshade::addon_event::draw_or_dispatch_indirect>(on_indirect);
		reshade::register_event<reshade::addon_event::bind_pipeline>(on_bind_pipeline);
		reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(on_bind_rt);
		reshade::register_event<reshade::addon_event::push_descriptors>(on_push);
		reshade::register_event<reshade::addon_event::map_buffer_region>(on_map);
		reshade::register_event<reshade::addon_event::update_buffer_region>(on_update);
		reshade::register_event<reshade::addon_event::unmap_buffer_region>(on_unmap);
		reshade::register_event<reshade::addon_event::draw>(on_draw);
		reshade::register_event<reshade::addon_event::draw_indexed>(on_draw_indexed);
		reshade::register_event<reshade::addon_event::present>(on_present);
		reshade::register_event<reshade::addon_event::init_effect_runtime>(on_init_runtime);
		reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_runtime);
		reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(on_reloaded);
		reshade::register_event<reshade::addon_event::destroy_device>(on_destroy_device);
	} else if (reason == DLL_PROCESS_DETACH) {
		reshade::unregister_addon(mod);
		if (g_log) { fclose(g_log); g_log = nullptr; }
	}
	return TRUE;
}
