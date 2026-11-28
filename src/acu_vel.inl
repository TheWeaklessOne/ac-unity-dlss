// Character motion vectors for ACU.
// Skinned vertex shaders are rewritten to run twice (last frame's camera and bones, then the current ones);
// their pixel shaders gain a render target that receives the screen motion. The bones of the last frame are
// still in the game's instance buffer, so a compute pass only has to pair each instance with its previous self.
constexpr uint32_t k_ring = 0x200000;
constexpr uint32_t k_entries = 8192;
constexpr uint32_t k_table_records = 8192;
constexpr uint64_t k_t19_size = 100663296ull;

struct SkinVS { ID3D11VertexShader *patched; uint32_t reg; };
constexpr uint32_t k_tab = 1u << 14;
struct TabE { std::atomic<uint64_t> key; std::atomic<SkinVS *> val; };
TabE g_tab[k_tab];
uint32_t tab_slot(uint64_t h) { return (uint32_t)(((h >> 4) * 0x9E3779B1ull) >> 8) & (k_tab - 1); }
SkinVS *skin_find(uint64_t h) {
	for (uint32_t i = tab_slot(h), n = 0; n < k_tab; ++n, i = (i + 1) & (k_tab - 1)) {
		const uint64_t k = g_tab[i].key.load(std::memory_order_acquire);
		if (k == h) return g_tab[i].val.load(std::memory_order_acquire);
		if (k == 0) return nullptr;
	}
	return nullptr;
}
void skin_set(uint64_t h, SkinVS *v) {
	for (uint32_t i = tab_slot(h), n = 0; n < k_tab; ++n, i = (i + 1) & (k_tab - 1)) {
		uint64_t e = 0;
		if (g_tab[i].key.compare_exchange_strong(e, h) || e == h) { g_tab[i].val.store(v, std::memory_order_release); return; }
	}
}

std::mutex g_vel_m;
std::unordered_map<uint64_t, std::vector<uint8_t>> g_ps_code;
std::unordered_map<uint64_t, ID3D11PixelShader *> g_ps_patched;
std::unordered_map<ID3D11BlendState *, ID3D11BlendState *> g_blends;
std::unordered_map<uint64_t, uint32_t> g_cb9_values;

struct ListState {
	SkinVS *vs = nullptr;
	uint64_t vs_h = 0, ps_h = 0, hs = 0;
	bool main = false, rt5 = false;
	uint32_t seen[32] = {}, nseen = 0, seen_frame = ~0u;
	uint64_t last_ps = 0; uint32_t last_reg = 0; ID3D11PixelShader *last_pp = nullptr;
	ID3D11BlendState *last_bs = nullptr, *last_nb = nullptr;
};
std::mutex g_list_m;
std::unordered_map<command_list *, ListState> g_list_map;
thread_local command_list *t_cmd = nullptr;
thread_local ListState *t_state = nullptr;
ListState &list_state(command_list *cmd) {
	if (cmd == t_cmd) return *t_state;
	std::lock_guard<std::mutex> l(g_list_m);
	ListState &s = g_list_map[cmd];
	t_cmd = cmd; t_state = &s;
	return s;
}

std::atomic<int> g_stat_on{0};
std::unordered_map<uint64_t, uint32_t> g_stat, g_vs_hash;
void stat_note(command_list *cmd, ListState &s, uint32_t kind) {
	auto *ctx = reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native());
	ID3D11DepthStencilState *ds = nullptr; UINT ref = 0;
	ctx->OMGetDepthStencilState(&ds, &ref);
	if (ds) ds->Release();
	std::lock_guard<std::mutex> l(g_vel_m);
	const auto it = g_vs_hash.find(s.vs_h);
	const uint32_t h = it == g_vs_hash.end() ? 0 : it->second;
	const uint64_t key = ((uint64_t)h << 32) | ((ref & 0xffu) << 8) | kind | (s.hs ? 16u : 0u) | (s.vs ? 32u : 0u) | (s.ps_h ? 64u : 0u);
	++g_stat[key];
}
void stat_write() {
	std::lock_guard<std::mutex> l(g_vel_m);
	if (FILE *f = _wfopen(wide(g_root + "acu_stat.txt").c_str(), L"w")) {
		for (const auto &kv : g_stat) fprintf(f, "%08x ref=%02x flags=%02x n=%u\n", (uint32_t)(kv.first >> 32), (uint32_t)(kv.first >> 8) & 0xff, (uint32_t)kv.first & 0xff, kv.second);
		fclose(f);
	}
	g_stat.clear();
}

std::atomic<uint64_t> g_t19{0};
std::atomic<bool> g_vel_ready{false}, g_vel_on{false};
std::atomic<int> g_cur{0};
std::atomic<uint32_t> g_skin_draws{0}, g_gathers{0}, g_ps_fail{0};
ID3D11ComputeShader *g_cs = nullptr;
ID3D11ShaderResourceView *g_t19_srv = nullptr, *g_remap_srv = nullptr, *g_list_srv[2] = {}, *g_count_srv[2] = {}, *g_vel_srv = nullptr;
ID3D11UnorderedAccessView *g_remap_uav = nullptr, *g_list_uav[2] = {}, *g_count_uav[2] = {};
ID3D11Buffer *g_prev_cb = nullptr, *g_count_buf[2] = {};
ID3D11Texture2D *g_vel_tex = nullptr;
ID3D11RenderTargetView *g_vel_rtv = nullptr;
float g_pass[160] = {};
bool g_pass_valid = false;

const char k_cs_src[] = R"(
struct Entry { uint mesh, mat, bone, pad; float3 pos; float pad2; };
cbuffer G9 : register(b9) { uint4 g; };
Buffer<uint4> T19 : register(t0);
StructuredBuffer<Entry> Prev : register(t1);
ByteAddressBuffer PrevCount : register(t2);
RWBuffer<uint4> Remap : register(u0);
RWStructuredBuffer<Entry> Cur : register(u1);
RWByteAddressBuffer CurCount : register(u2);
static const uint RING = 0x200000;
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint a = g.y + id.x * 2;
	if (a + 1 >= RING) return;
	const uint4 r0 = T19[a], r1 = T19[a + 1];
	uint4 o0 = r0;
	const bool ok = r0.y == r0.x + 1 && r0.w != 0 && r0.w < RING && r0.y < RING && r1.y != 0 && ((a - r0.x) & (RING - 1)) < 400000;
	if (ok)
	{
		const float3 p = asfloat(uint3(T19[r0.y].w, T19[r0.y + 1].w, T19[r0.y + 2].w));
		const uint n = min(PrevCount.Load(0), 8192);
		float best = 4.0;
		uint bi = 0xffffffff;
		for (uint j = 0; j < n; ++j)
		{
			if (Prev[j].mesh != r1.y) continue;
			const float3 d = p - Prev[j].pos;
			const float dd = dot(d, d);
			if (dd < best) { best = dd; bi = j; }
		}
		if (bi != 0xffffffff) { o0.y = Prev[bi].mat; o0.w = Prev[bi].bone; }
		uint c;
		CurCount.InterlockedAdd(0, 1, c);
		if (c < 8192)
		{
			Entry e;
			e.mesh = r1.y; e.mat = r0.y; e.bone = r0.w; e.pad = 0; e.pos = p; e.pad2 = 0;
			Cur[c] = e;
		}
	}
	Remap[a] = o0;
	Remap[a + 1] = r1;
}
)";

bool vel_target(ID3D11Device *d) {
	if (g_vel_rtv) { g_vel_rtv->Release(); g_vel_rtv = nullptr; }
	if (g_vel_srv) { g_vel_srv->Release(); g_vel_srv = nullptr; }
	if (g_vel_tex) { g_vel_tex->Release(); g_vel_tex = nullptr; }
	D3D11_TEXTURE2D_DESC td{}; td.Width = g_width; td.Height = g_height; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(d->CreateTexture2D(&td, nullptr, &g_vel_tex))) { logf("vel tex failed"); return false; }
	d->CreateRenderTargetView(g_vel_tex, nullptr, &g_vel_rtv);
	d->CreateShaderResourceView(g_vel_tex, nullptr, &g_vel_srv);
	logf("velocity target %ux%u", g_width, g_height);
	return g_vel_rtv && g_vel_srv;
}
bool vel_init(ID3D11Device *d) {
	HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
	const auto compile = m ? reinterpret_cast<pD3DCompile>(GetProcAddress(m, "D3DCompile")) : nullptr;
	if (!compile) { logf("no d3dcompiler"); return false; }
	ID3DBlob *code = nullptr, *err = nullptr;
	HRESULT hr = compile(k_cs_src, sizeof(k_cs_src) - 1, "acu_vel", nullptr, nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
	if (FAILED(hr)) { logf("cs compile %08x %s", (unsigned)hr, err ? (const char *)err->GetBufferPointer() : ""); return false; }
	hr = d->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &g_cs);
	code->Release();
	if (FAILED(hr)) { logf("cs create %08x", (unsigned)hr); return false; }

	D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	sv.Format = DXGI_FORMAT_R32G32B32A32_UINT; sv.Buffer.FirstElement = 0; sv.Buffer.NumElements = (UINT)(k_t19_size / 16);
	if (FAILED(d->CreateShaderResourceView(reinterpret_cast<ID3D11Resource *>(g_t19.load()), &sv, &g_t19_srv))) { logf("t19 view failed"); return false; }

	D3D11_BUFFER_DESC bd{}; bd.Usage = D3D11_USAGE_DEFAULT; bd.ByteWidth = k_ring * 16; bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
	ID3D11Buffer *remap = nullptr;
	if (FAILED(d->CreateBuffer(&bd, nullptr, &remap))) { logf("remap failed"); return false; }
	sv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; sv.Buffer.NumElements = k_ring;
	d->CreateShaderResourceView(remap, &sv, &g_remap_srv);
	D3D11_UNORDERED_ACCESS_VIEW_DESC uv{}; uv.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; uv.Format = DXGI_FORMAT_R32G32B32A32_UINT; uv.Buffer.NumElements = k_ring;
	d->CreateUnorderedAccessView(remap, &uv, &g_remap_uav);

	for (int i = 0; i < 2; ++i) {
		D3D11_BUFFER_DESC ld{}; ld.Usage = D3D11_USAGE_DEFAULT; ld.ByteWidth = k_entries * 32; ld.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		ld.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; ld.StructureByteStride = 32;
		ID3D11Buffer *b = nullptr;
		if (FAILED(d->CreateBuffer(&ld, nullptr, &b))) { logf("list failed"); return false; }
		D3D11_SHADER_RESOURCE_VIEW_DESC s2{}; s2.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; s2.Format = DXGI_FORMAT_UNKNOWN; s2.Buffer.NumElements = k_entries;
		d->CreateShaderResourceView(b, &s2, &g_list_srv[i]);
		D3D11_UNORDERED_ACCESS_VIEW_DESC u2{}; u2.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; u2.Format = DXGI_FORMAT_UNKNOWN; u2.Buffer.NumElements = k_entries;
		d->CreateUnorderedAccessView(b, &u2, &g_list_uav[i]);

		D3D11_BUFFER_DESC cd{}; cd.Usage = D3D11_USAGE_DEFAULT; cd.ByteWidth = 16; cd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS; cd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
		if (FAILED(d->CreateBuffer(&cd, nullptr, &g_count_buf[i]))) { logf("count failed"); return false; }
		D3D11_SHADER_RESOURCE_VIEW_DESC s3{}; s3.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX; s3.Format = DXGI_FORMAT_R32_TYPELESS; s3.BufferEx.NumElements = 4; s3.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
		d->CreateShaderResourceView(g_count_buf[i], &s3, &g_count_srv[i]);
		D3D11_UNORDERED_ACCESS_VIEW_DESC u3{}; u3.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; u3.Format = DXGI_FORMAT_R32_TYPELESS; u3.Buffer.NumElements = 4; u3.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
		d->CreateUnorderedAccessView(g_count_buf[i], &u3, &g_count_uav[i]);
	}
	D3D11_BUFFER_DESC pd{}; pd.Usage = D3D11_USAGE_DEFAULT; pd.ByteWidth = 640; pd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (FAILED(d->CreateBuffer(&pd, nullptr, &g_prev_cb))) { logf("cb failed"); return false; }
	return vel_target(d) && g_remap_srv && g_remap_uav;
}
ID3D11PixelShader *patched_ps(ID3D11Device *d, uint64_t ps, uint32_t reg) {
	const uint64_t key = ps ^ ((uint64_t)reg << 56);
	std::lock_guard<std::mutex> l(g_vel_m);
	const auto it = g_ps_patched.find(key);
	if (it != g_ps_patched.end()) return it->second;
	ID3D11PixelShader *out = nullptr;
	const auto c = g_ps_code.find(ps);
	if (c != g_ps_code.end()) {
		std::vector<uint8_t> o;
		if (dxbc::patch_ps(c->second.data(), c->second.size(), reg, o)) {
			const HRESULT hr = d->CreatePixelShader(o.data(), o.size(), nullptr, &out);
			if (FAILED(hr)) { logf("ps create %08x reg %u", (unsigned)hr, reg); out = nullptr; ++g_ps_fail; }
		} else { logf("ps patch failed reg %u", reg); ++g_ps_fail; }
	}
	g_ps_patched[key] = out;
	return out;
}
ID3D11BlendState *blend_clone(ID3D11Device *d, ID3D11BlendState *bs) {
	std::lock_guard<std::mutex> l(g_vel_m);
	const auto it = g_blends.find(bs);
	if (it != g_blends.end()) return it->second;
	D3D11_BLEND_DESC desc{};
	if (bs) bs->GetDesc(&desc);
	else for (auto &r : desc.RenderTarget) { r.SrcBlend = r.SrcBlendAlpha = D3D11_BLEND_ONE; r.DestBlend = r.DestBlendAlpha = D3D11_BLEND_ZERO; r.BlendOp = r.BlendOpAlpha = D3D11_BLEND_OP_ADD; r.RenderTargetWriteMask = 0xF; }
	if (!desc.IndependentBlendEnable) { for (int i = 1; i < 8; ++i) desc.RenderTarget[i] = desc.RenderTarget[0]; desc.IndependentBlendEnable = TRUE; }
	auto &r = desc.RenderTarget[5];
	r.BlendEnable = FALSE; r.SrcBlend = r.SrcBlendAlpha = D3D11_BLEND_ONE; r.DestBlend = r.DestBlendAlpha = D3D11_BLEND_ZERO; r.BlendOp = r.BlendOpAlpha = D3D11_BLEND_OP_ADD; r.RenderTargetWriteMask = 0xF;
	ID3D11BlendState *n = nullptr;
	if (FAILED(d->CreateBlendState(&desc, &n))) n = nullptr;
	if (bs) bs->AddRef();
	g_blends[bs] = n;
	return n;
}
void run_gather(ID3D11DeviceContext *ctx, ID3D11Buffer *cb9) {
	ID3D11ComputeShader *ocs = nullptr; ctx->CSGetShader(&ocs, nullptr, nullptr);
	ID3D11ShaderResourceView *osrv[3] = {}; ctx->CSGetShaderResources(0, 3, osrv);
	ID3D11UnorderedAccessView *ouav[3] = {}; ctx->CSGetUnorderedAccessViews(0, 3, ouav);
	ID3D11Buffer *ocb = nullptr; ctx->CSGetConstantBuffers(9, 1, &ocb);
	const int cur = g_cur.load(std::memory_order_relaxed);
	ID3D11ShaderResourceView *nul = nullptr;
	ctx->VSSetShaderResources(126, 1, &nul);
	ID3D11ShaderResourceView *srv[3] = {g_t19_srv, g_list_srv[!cur], g_count_srv[!cur]};
	ID3D11UnorderedAccessView *uav[3] = {g_remap_uav, g_list_uav[cur], g_count_uav[cur]};
	ctx->CSSetShader(g_cs, nullptr, 0);
	ctx->CSSetConstantBuffers(9, 1, &cb9);
	ctx->CSSetShaderResources(0, 3, srv);
	ctx->CSSetUnorderedAccessViews(0, 3, uav, nullptr);
	ctx->Dispatch(k_table_records / 64, 1, 1);
	ctx->CSSetUnorderedAccessViews(0, 3, ouav, nullptr);
	ctx->CSSetShaderResources(0, 3, osrv);
	ctx->CSSetConstantBuffers(9, 1, &ocb);
	ctx->CSSetShader(ocs, nullptr, 0);
	if (ocs) ocs->Release();
	for (auto *v : osrv) if (v) v->Release();
	for (auto *v : ouav) if (v) v->Release();
	if (ocb) ocb->Release();
	g_gathers.fetch_add(1, std::memory_order_relaxed);
}
bool vel_draw(command_list *cmd, ListState &s, resource args, uint64_t off) {
	auto *ctx = reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native());
	ID3D11Device *dev = reinterpret_cast<ID3D11Device *>(cmd->get_device()->get_native());
	const uint32_t reg = s.vs->reg;
	ID3D11PixelShader *pp = s.last_pp;
	if (s.last_ps != s.ps_h || s.last_reg != reg) { pp = patched_ps(dev, s.ps_h, reg); s.last_ps = s.ps_h; s.last_reg = reg; s.last_pp = pp; }
	if (!pp) return false;
	ID3D11Buffer *cb9 = nullptr;
	ctx->VSGetConstantBuffers(9, 1, &cb9);
	if (!cb9) return false;
	const uint32_t frame = g_presents.load(std::memory_order_relaxed);
	if (s.seen_frame != frame) { s.seen_frame = frame; s.nseen = 0; }
	uint32_t base = ~0u;
	{
		std::lock_guard<std::mutex> l(g_vel_m);
		const auto it = g_cb9_values.find(reinterpret_cast<uint64_t>(cb9));
		if (it != g_cb9_values.end()) base = it->second;
	}
	bool known = false;
	if (base != ~0u) for (uint32_t i = 0; i < s.nseen; ++i) if (s.seen[i] == base) { known = true; break; }
	if (!known) {
		run_gather(ctx, cb9);
		if (base != ~0u && s.nseen < 32) s.seen[s.nseen++] = base;
	}
	if (!s.rt5) {
		ID3D11RenderTargetView *rtv[8] = {}; ID3D11DepthStencilView *dsv = nullptr;
		ctx->OMGetRenderTargets(8, rtv, &dsv);
		ID3D11RenderTargetView *set[8]; memcpy(set, rtv, sizeof(set));
		set[5] = g_vel_rtv;
		ctx->OMSetRenderTargets(8, set, dsv);
		for (auto *v : rtv) if (v) v->Release();
		if (dsv) dsv->Release();
		s.rt5 = true;
	}
	ID3D11BlendState *bs = nullptr; FLOAT bf[4] = {}; UINT sm = 0;
	ctx->OMGetBlendState(&bs, bf, &sm);
	ID3D11BlendState *nb = s.last_nb;
	if (bs != s.last_bs || !nb) { nb = blend_clone(dev, bs); s.last_bs = bs; s.last_nb = nb; }
	ctx->VSSetShaderResources(126, 1, &g_remap_srv);
	ctx->VSSetConstantBuffers(13, 1, &g_prev_cb);
	ctx->VSSetShader(s.vs->patched, nullptr, 0);
	ctx->PSSetShader(pp, nullptr, 0);
	if (nb) ctx->OMSetBlendState(nb, bf, sm);
	ctx->DrawIndexedInstancedIndirect(reinterpret_cast<ID3D11Buffer *>(args.handle), (UINT)off);
	ctx->VSSetShader(reinterpret_cast<ID3D11VertexShader *>(s.vs_h), nullptr, 0);
	ctx->PSSetShader(reinterpret_cast<ID3D11PixelShader *>(s.ps_h), nullptr, 0);
	ctx->OMSetBlendState(bs, bf, sm);
	if (bs) bs->Release();
	cb9->Release();
	g_skin_draws.fetch_add(1, std::memory_order_relaxed);
	return true;
}
void vel_frame_end(ID3D11DeviceContext *ctx) {
	if (g_pass_valid) {
		float t[160] = {};
		memcpy(t, g_pass, sizeof(t));
		const float p02 = t[10 * 4 + 2], p12 = t[11 * 4 + 2];
		const float *v2 = t + 8 * 4;
		for (int j = 0; j < 3; ++j) { t[18 * 4 + j] -= p02 * v2[j]; t[19 * 4 + j] -= p12 * v2[j]; }
		ctx->UpdateSubresource(g_prev_cb, 0, nullptr, t, 0, 0);
	}
	const int cur = !g_cur.load(std::memory_order_relaxed);
	g_cur.store(cur, std::memory_order_relaxed);
	const UINT z[4] = {};
	ctx->ClearUnorderedAccessViewUint(g_count_uav[cur], z);
	const FLOAT c[4] = {};
	if (g_vel_rtv) ctx->ClearRenderTargetView(g_vel_rtv, c);
}
void vel_dump(ID3D11DeviceContext *ctx, ID3D11Device *d) {
	D3D11_TEXTURE2D_DESC td{}; g_vel_tex->GetDesc(&td);
	td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ID3D11Texture2D *st = nullptr;
	if (FAILED(d->CreateTexture2D(&td, nullptr, &st))) return;
	ctx->CopyResource(st, g_vel_tex);
	D3D11_MAPPED_SUBRESOURCE m{};
	if (SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
		if (FILE *f = _wfopen(wide(g_root + "acu_vel.bin").c_str(), L"wb")) {
			const uint32_t hdr[4] = {td.Width, td.Height, m.RowPitch, 0};
			fwrite(hdr, 4, 4, f); fwrite(m.pData, 1, (size_t)m.RowPitch * td.Height, f); fclose(f);
		}
		ctx->Unmap(st, 0);
	}
	st->Release();
	if (const uint64_t mr = g_motion_res.load()) {
		auto *src = reinterpret_cast<ID3D11Texture2D *>(mr);
		D3D11_TEXTURE2D_DESC md{}; src->GetDesc(&md);
		md.Usage = D3D11_USAGE_STAGING; md.BindFlags = 0; md.CPUAccessFlags = D3D11_CPU_ACCESS_READ; md.MiscFlags = 0;
		ID3D11Texture2D *ms = nullptr;
		if (SUCCEEDED(d->CreateTexture2D(&md, nullptr, &ms))) {
			ctx->CopyResource(ms, src);
			if (SUCCEEDED(ctx->Map(ms, 0, D3D11_MAP_READ, 0, &m))) {
				if (FILE *f = _wfopen(wide(g_root + "acu_mot.bin").c_str(), L"wb")) {
					const uint32_t hdr[4] = {md.Width, md.Height, m.RowPitch, 0};
					fwrite(hdr, 4, 4, f); fwrite(m.pData, 1, (size_t)m.RowPitch * md.Height, f); fclose(f);
				}
				ctx->Unmap(ms, 0);
			}
			ms->Release();
		}
	}
	D3D11_BUFFER_DESC bd{}; g_count_buf[g_cur.load()]->GetDesc(&bd);
	bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.MiscFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ID3D11Buffer *sb = nullptr;
	if (SUCCEEDED(d->CreateBuffer(&bd, nullptr, &sb))) {
		ctx->CopyResource(sb, g_count_buf[g_cur.load()]);
		if (SUCCEEDED(ctx->Map(sb, 0, D3D11_MAP_READ, 0, &m))) { logf("instances this frame %u", *static_cast<uint32_t *>(m.pData)); ctx->Unmap(sb, 0); }
		sb->Release();
	}
	logf("skin draws %u gathers %u ps_fail %u jit %.3f %.3f", g_skin_draws.load(), g_gathers.load(), g_ps_fail.load(), g_jit ? g_jit[0] : 0.f, g_jit ? g_jit[1] : 0.f);
	for (int r : {10, 11, 18, 19, 20, 21, 22}) logf("pass row %d: %g %g %g %g", r, g_pass[r * 4], g_pass[r * 4 + 1], g_pass[r * 4 + 2], g_pass[r * 4 + 3]);
}
