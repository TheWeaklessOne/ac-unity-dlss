// Minimal DXBC rewriting for ACU: adds previous-frame position output to skinned vertex shaders
// and a velocity render-target output to the pixel shaders they feed.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace dxbc {
using u8 = uint8_t; using u32 = uint32_t;

constexpr u32 fourcc(const char *s) { return (u32)(u8)s[0] | ((u32)(u8)s[1] << 8) | ((u32)(u8)s[2] << 16) | ((u32)(u8)s[3] << 24); }
struct Chunk { u32 id; std::vector<u8> data; };
struct Container { std::vector<Chunk> chunks; };

inline bool parse(const void *code, size_t size, Container &c) {
	const u8 *p = static_cast<const u8 *>(code);
	if (size < 32 || memcmp(p, "DXBC", 4) != 0) return false;
	u32 n; memcpy(&n, p + 28, 4);
	if (32 + 4ull * n > size) return false;
	for (u32 i = 0; i < n; ++i) {
		u32 off; memcpy(&off, p + 32 + 4 * i, 4);
		if (off + 8ull > size) return false;
		u32 id, len; memcpy(&id, p + off, 4); memcpy(&len, p + off + 4, 4);
		if (off + 8ull + len > size) return false;
		Chunk ch{id, std::vector<u8>(p + off + 8, p + off + 8 + len)};
		c.chunks.push_back(std::move(ch));
	}
	return true;
}
inline Chunk *find(Container &c, u32 id) { for (Chunk &ch : c.chunks) if (ch.id == id) return &ch; return nullptr; }

// DXBC checksum: MD5 over everything after the hash with a non-standard final block.
inline u32 rol(u32 x, u32 c) { return (x << c) | (x >> (32 - c)); }
inline void md5_block(u32 s[4], const u32 x[16]) {
	static const u32 K[64] = {
		0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
		0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
		0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
		0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
	static const u32 R[64] = {7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
	u32 a = s[0], b = s[1], c = s[2], d = s[3];
	for (u32 i = 0; i < 64; ++i) {
		u32 f, g;
		if (i < 16) { f = (b & c) | (~b & d); g = i; }
		else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
		else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
		else { f = c ^ (b | ~d); g = (7 * i) & 15; }
		const u32 t = d; d = c; c = b;
		b = b + rol(a + f + K[i] + x[g], R[i]);
		a = t;
	}
	s[0] += a; s[1] += b; s[2] += c; s[3] += d;
}
inline void checksum(const u8 *blob, u32 size, u32 out[4]) {
	const u8 *p = blob + 20; u32 n = size - 20;
	u32 s[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
	u32 x[16];
	u32 left = n;
	while (left >= 64) { memcpy(x, p, 64); md5_block(s, x); p += 64; left -= 64; }
	const u32 bits = n * 8, bits2 = (bits >> 2) | 1;
	u8 b[64] = {};
	if (left < 56) {
		memcpy(b, &bits, 4); memcpy(b + 4, p, left); b[4 + left] = 0x80;
		memcpy(b + 60, &bits2, 4);
		memcpy(x, b, 64); md5_block(s, x);
	} else {
		memcpy(b, p, left); b[left] = 0x80;
		memcpy(x, b, 64); md5_block(s, x);
		memset(b, 0, 64);
		memcpy(b, &bits, 4); memcpy(b + 60, &bits2, 4);
		memcpy(x, b, 64); md5_block(s, x);
	}
	memcpy(out, s, 16);
}
inline std::vector<u8> build(const Container &c) {
	u32 total = 32 + 4 * (u32)c.chunks.size();
	for (const Chunk &ch : c.chunks) total += 8 + (u32)ch.data.size();
	std::vector<u8> o(total, 0);
	memcpy(o.data(), "DXBC", 4);
	const u32 ver = 1, cnt = (u32)c.chunks.size();
	memcpy(&o[20], &ver, 4); memcpy(&o[24], &total, 4); memcpy(&o[28], &cnt, 4);
	u32 pos = 32 + 4 * cnt;
	for (u32 i = 0; i < cnt; ++i) {
		memcpy(&o[32 + 4 * i], &pos, 4);
		const Chunk &ch = c.chunks[i];
		const u32 len = (u32)ch.data.size();
		memcpy(&o[pos], &ch.id, 4); memcpy(&o[pos + 4], &len, 4);
		if (len) memcpy(&o[pos + 8], ch.data.data(), len);
		pos += 8 + len;
	}
	u32 h[4]; checksum(o.data(), total, h);
	memcpy(&o[4], h, 16);
	return o;
}

struct SigElem { const char *name; u32 index, sysval, comptype, reg, mask_rw; };
// Appends elements to an ISGN/OSGN chunk.
inline void sig_append(Chunk &ch, const std::vector<SigElem> &add) {
	u32 count, eight; memcpy(&count, ch.data.data(), 4); memcpy(&eight, ch.data.data() + 4, 4);
	const u32 hdr = 8, old_el = 24 * count, delta = 24 * (u32)add.size();
	std::vector<u8> strings(ch.data.begin() + hdr + old_el, ch.data.end());
	std::vector<u8> out(hdr + old_el + delta, 0);
	const u32 nc = count + (u32)add.size();
	memcpy(out.data(), &nc, 4); memcpy(out.data() + 4, &eight, 4);
	memcpy(out.data() + hdr, ch.data.data() + hdr, old_el);
	for (u32 i = 0; i < count; ++i) { u32 no; memcpy(&no, &out[hdr + 24 * i], 4); no += delta; memcpy(&out[hdr + 24 * i], &no, 4); }
	out.insert(out.end(), strings.begin(), strings.end());
	for (size_t i = 0; i < add.size(); ++i) {
		const u32 no = (u32)out.size();
		out.insert(out.end(), add[i].name, add[i].name + strlen(add[i].name) + 1);
		const u32 e[6] = {no, add[i].index, add[i].sysval, add[i].comptype, add[i].reg, add[i].mask_rw};
		memcpy(&out[hdr + old_el + 24 * i], e, 24);
	}
	while (out.size() % 4) out.push_back(0xAB);
	ch.data = std::move(out);
}
inline u32 sig_next_reg(const Chunk &ch) {
	u32 count; memcpy(&count, ch.data.data(), 4);
	u32 m = 0;
	for (u32 i = 0; i < count; ++i) { u32 r; memcpy(&r, &ch.data[8 + 24 * i + 16], 4); if (r + 1 > m) m = r + 1; }
	return m;
}
inline bool sig_elem(const Chunk &ch, const char *name, u32 index, u32 e[6]) {
	u32 count; memcpy(&count, ch.data.data(), 4);
	for (u32 i = 0; i < count; ++i) {
		memcpy(e, &ch.data[8 + 24 * i], 24);
		if (e[0] < ch.data.size() && strcmp(reinterpret_cast<const char *>(&ch.data[e[0]]), name) == 0 && e[1] == index) return true;
	}
	return false;
}

enum : u32 { OP_ADD = 0, OP_DIV = 14, OP_IADD = 30, OP_IMAD = 35, OP_IMUL = 38, OP_LD = 45, OP_CUSTOM = 53, OP_MOV = 54, OP_RET = 62, OP_RETC = 63, OP_UDIV = 78, OP_UMUL = 81,
	OP_DCL_RES = 88, OP_DCL_CB = 89, OP_DCL_INPUT_PS = 98, OP_DCL_OUT = 101, OP_DCL_OUT_SGV = 102, OP_DCL_OUT_SIV = 103, OP_DCL_TEMPS = 104, OP_DCL_GLOBAL = 106, OP_DCL_INDEXABLE = 105 };
enum : u32 { T_TEMP = 0, T_INPUT = 1, T_OUTPUT = 2, T_IMM32 = 4, T_IMM64 = 5, T_RES = 7, T_CB = 8, T_NULL = 13 };

inline bool is_decl(u32 op) { return (op >= 88 && op <= 106) || (op >= 143 && op <= 163) || op == OP_CUSTOM; }
inline u32 inst_len(const u32 *t) { const u32 op = t[0] & 0x7ff; return op == OP_CUSTOM ? t[1] : (t[0] >> 24) & 0x7f; }

struct Operand { u32 pos, type, dim, ncomp, sel, comp, idxpos; bool ext; };
inline u32 parse_operand(const u32 *t, u32 i, Operand &o) {
	const u32 tok = t[i];
	o.pos = i; o.ncomp = tok & 3; o.sel = (tok >> 2) & 3; o.comp = (tok >> 4) & 0xff; o.type = (tok >> 12) & 0xff; o.dim = (tok >> 20) & 3; o.idxpos = 0; o.ext = (tok >> 31) != 0;
	const u32 rep[3] = {(tok >> 22) & 7, (tok >> 25) & 7, (tok >> 28) & 7};
	bool ext = (tok >> 31) != 0;
	++i;
	while (ext) { ext = (t[i] >> 31) != 0; ++i; }
	if (o.type == T_IMM32) return i + (o.ncomp == 2 ? 4 : 1);
	if (o.type == T_IMM64) return i + (o.ncomp == 2 ? 8 : 2);
	for (u32 d = 0; d < o.dim; ++d) {
		if (d == 0) o.idxpos = i;
		switch (rep[d]) {
		case 0: i += 1; break;
		case 1: i += 2; break;
		case 2: { Operand r; i = parse_operand(t, i, r); break; }
		case 3: { i += 1; Operand r; i = parse_operand(t, i, r); break; }
		case 4: { i += 2; Operand r; i = parse_operand(t, i, r); break; }
		default: break;
		}
	}
	return i;
}
inline u32 first_operand(const u32 *t, u32 pos) {
	u32 i = pos + 1; bool ext = (t[pos] >> 31) != 0;
	while (ext) { ext = (t[i] >> 31) != 0; ++i; }
	return i;
}
inline void operands(const u32 *t, u32 pos, u32 len, std::vector<Operand> &out) {
	out.clear();
	u32 i = first_operand(t, pos);
	while (i < pos + len) { Operand o; i = parse_operand(t, i, o); out.push_back(o); }
}
inline u32 src_comp(const Operand &o, u32 c) { return o.sel == 1 ? (o.comp >> (2 * c)) & 3 : o.sel == 2 ? o.comp & 3 : c; }

// A skinned vertex shader pulls vertices from t53 and bones from t19, 3 rows per bone.
inline bool is_skinned_vs(const void *code, size_t size) {
	Container c;
	if (!parse(code, size, c)) return false;
	Chunk *shex = find(c, fourcc("SHEX"));
	if (!shex) return false;
	const u32 *t = reinterpret_cast<const u32 *>(shex->data.data());
	const u32 n = t[1];
	if (((t[0] >> 16) & 0xffff) != 1) return false; // vertex shader
	bool t19 = false, t53 = false, bones = false;
	std::vector<Operand> ops;
	for (u32 i = 2; i < n;) {
		const u32 op = t[i] & 0x7ff, len = inst_len(t + i);
		if (len == 0) return false;
		if (op == OP_DCL_RES || op == 162) {
			Operand o; parse_operand(t, first_operand(t, i), o);
			if (o.type == T_RES && o.idxpos) { if (t[o.idxpos] == 19) t19 = true; if (t[o.idxpos] == 53) t53 = true; }
		} else if (op == OP_IMAD) {
			operands(t, i, len, ops);
			if (ops.size() == 4 && ops[2].type == T_IMM32 && ops[2].ncomp == 2) {
				const u32 *v = t + ops[2].pos + 1;
				if (v[0] == 3 && v[1] == 3 && v[2] == 3 && v[3] == 3) bones = true;
			}
		}
		i += len;
	}
	return t19 && t53 && bones;
}

// Returns the patched vertex shader; out_reg receives the first added output register.
// The body runs twice: first with last frame's camera (cb13) and instance records (t126),
// then unchanged. Its outputs gain the previous and the current clip position.
inline bool patch_vs(const void *code, size_t size, std::vector<u8> &out, u32 &out_reg, u32 *table_loads = nullptr) {
	Container c;
	if (!parse(code, size, c)) return false;
	Chunk *shex = find(c, fourcc("SHEX")), *osgn = find(c, fourcc("OSGN"));
	if (!shex || !osgn) return false;
	const u32 *t = reinterpret_cast<const u32 *>(shex->data.data());
	const u32 total = t[1];
	u32 body = 0, temps = 0;
	for (u32 i = 2; i < total;) {
		const u32 op = t[i] & 0x7ff, len = inst_len(t + i);
		if (len == 0) return false;
		if (!is_decl(op)) { body = i; break; }
		if (op == OP_DCL_TEMPS) temps = t[i + 1];
		i += len;
	}
	if (body == 0 || temps == 0 || temps > 200) return false;
	const u32 reg = sig_next_reg(*osgn) > 16 ? sig_next_reg(*osgn) : 16; // above any system-value pixel input
	out_reg = reg;
	const u32 r_prev = temps, r_cur = temps + 1, r_dump = temps + 2;
	std::vector<u32> o = {t[0], 0};
	bool added_res = false, added_out = false;
	for (u32 i = 2; i < body;) {
		const u32 op = t[i] & 0x7ff, len = inst_len(t + i);
		if (!added_res && op != OP_DCL_GLOBAL && op != OP_DCL_CB) {
			added_res = true;
			o.insert(o.end(), {0x04000059u, 0x00208E46u, 13u, 40u});            // dcl_constantbuffer cb13[40], immediateIndexed
		}
		if (!added_out && op == OP_DCL_TEMPS) {
			added_out = true;
			o.insert(o.end(), {0x03000065u, 0x001020F2u, reg});                 // dcl_output
			o.insert(o.end(), {0x03000065u, 0x001020F2u, reg + 1});
		}
		if (op == OP_DCL_TEMPS) { o.push_back(t[i]); o.push_back(temps + 3); i += len; continue; }
		for (u32 k = 0; k < len; ++k) o.push_back(t[i + k]);
		i += len;
	}
	if (!added_out) return false;
	// The extra resource declaration must precede the input declarations; find them again.
	{
		size_t ins = 0;
		for (size_t i = 2; i < o.size();) {
			const u32 op = o[i] & 0x7ff, len = inst_len(&o[i]);
			if (op == 95 || op == 96 || op == 97) { ins = i; break; }
			i += len;
		}
		if (ins == 0) return false;
		o.insert(o.begin() + ins, {0x04000858u, 0x00107E46u, 126u, 0x00005555u}); // dcl_resource_buffer (float) t126
	}
	std::vector<u8> taint(temps + 4, 0);
	u32 loads = 0;
	std::vector<Operand> ops;
	for (int pass = 0; pass < 2; ++pass) {
		for (u32 i = body; i < total;) {
			const u32 op = t[i] & 0x7ff, len = inst_len(t + i);
			if (op == OP_RET || op == OP_RETC) {
				if (i + len < total || op == OP_RETC) return false;
				break;
			}
			if (op == 31 || op == 48 || op == 76) return false; // branches never occur in these shaders
			const size_t start = o.size();
			for (u32 k = 0; k < len; ++k) o.push_back(t[i + k]);
			operands(t, i, len, ops);
			const auto tok_at = [&](u32 p) -> u32 & { return o[start + (p - i)]; };
			for (const Operand &x : ops) {
				if (x.type == T_OUTPUT) {
					const u32 r = t[x.idxpos];
					u32 &tk = tok_at(x.pos);
					if (pass == 0) { tk = (tk & ~(0xffu << 12)) | (T_TEMP << 12); tok_at(x.idxpos) = r == 0 ? r_prev : r_dump; }
					else if (r == 0) { tk = (tk & ~(0xffu << 12)) | (T_TEMP << 12); tok_at(x.idxpos) = r_cur; }
				} else if (pass == 0 && x.type == T_CB && t[x.idxpos] == 2) {
					tok_at(x.idxpos) = 13;
				}
			}
			if (pass == 0) {
				const bool two_dst = op == OP_IMUL || op == OP_UMUL || op == OP_UDIV;
				const size_t first_src = two_dst ? 2 : 1;
				const Operand *dst = nullptr;
				if (!ops.empty() && ops[0].type == T_TEMP && ops[0].sel == 0) dst = &ops[0];
				if (op == OP_LD && ops.size() >= 3 && ops[1].type == T_TEMP && ops[2].type == T_RES && t[ops[2].idxpos] == 19) {
					if (taint[t[ops[1].idxpos]] >> src_comp(ops[1], 0) & 1) { tok_at(ops[2].idxpos) = 126; ++loads; }
				}
				if (dst) {
					const u32 dr = t[dst->idxpos], mask = dst->comp & 0xf;
					u8 nt = taint[dr] & ~mask;
					if (op == OP_IADD || op == OP_IMAD) {
						for (u32 k = 0; k < 4; ++k) {
							if (!(mask >> k & 1)) continue;
							bool hit = false;
							for (size_t s = first_src; s < ops.size(); ++s) {
								const Operand &a = ops[s];
								if (a.type == T_CB && t[a.idxpos] == 9) hit = true;
								else if (a.type == T_TEMP && (taint[t[a.idxpos]] >> src_comp(a, k) & 1)) hit = true;
							}
							if (hit) nt |= (u8)(1 << k);
						}
					}
					taint[dr] = nt;
				}
			}
			i += len;
		}
		if (pass == 0 && table_loads) *table_loads = loads;
	}
	if (loads == 0) return false;
	o.insert(o.end(), {0x05000036u, 0x001020F2u, 0u, 0x00100E46u, r_cur});        // mov o0, cur
	o.insert(o.end(), {0x05000036u, 0x001020F2u, reg, 0x00100E46u, r_prev});      // mov oN, prev
	o.insert(o.end(), {0x05000036u, 0x001020F2u, reg + 1, 0x00100E46u, r_cur});   // mov oN+1, cur
	o.push_back(0x0100003Eu);                                                     // ret
	o[1] = (u32)o.size();
	shex->data.assign(reinterpret_cast<const u8 *>(o.data()), reinterpret_cast<const u8 *>(o.data()) + o.size() * 4);
	sig_append(*osgn, {{"ACUMV", 0, 0, 3, reg, 0xF}, {"ACUMV", 1, 0, 3, reg + 1, 0xF}});
	out = build(c);
	return true;
}

// Adds SV_Target5 = (prev NDC - cur NDC, 0, 1) to a pixel shader. in_reg is patch_vs's out_reg.
inline bool patch_ps(const void *code, size_t size, u32 in_reg, std::vector<u8> &out) {
	Container c;
	if (!parse(code, size, c)) return false;
	Chunk *shex = find(c, fourcc("SHEX")), *isgn = find(c, fourcc("ISGN")), *osgn = find(c, fourcc("OSGN"));
	if (!shex || !isgn || !osgn) return false;
	u32 e[6];
	if (!sig_elem(*osgn, "SV_Target", 0, e)) return false;
	const u32 *t = reinterpret_cast<const u32 *>(shex->data.data());
	const u32 total = t[1];
	if (((t[0] >> 16) & 0xffff) != 0) return false; // pixel shader
	u32 body = 0, temps = 0; bool has_temps = false;
	for (u32 i = 2; i < total;) {
		const u32 op = t[i] & 0x7ff, len = inst_len(t + i);
		if (len == 0) return false;
		if (!is_decl(op)) { body = i; break; }
		if (op == OP_DCL_TEMPS) { temps = t[i + 1]; has_temps = true; }
		i += len;
	}
	if (body == 0) return false;
	const u32 rt = temps;
	std::vector<u32> o = {t[0], 0};
	bool added = false;
	const auto add_io = [&]() {
		if (added) return;
		added = true;
		o.insert(o.end(), {0x03001062u, 0x001010F2u, in_reg});     // dcl_input_ps linear
		o.insert(o.end(), {0x03001062u, 0x001010F2u, in_reg + 1});
		o.insert(o.end(), {0x03000065u, 0x001020F2u, 5u});         // dcl_output o5
	};
	for (u32 i = 2; i < body;) {
		const u32 op = t[i] & 0x7ff, len = inst_len(t + i);
		if (op == OP_DCL_OUT || op == OP_DCL_OUT_SGV || op == OP_DCL_OUT_SIV || op == OP_DCL_TEMPS || op == OP_DCL_INDEXABLE) add_io();
		if (op == OP_DCL_TEMPS) { o.push_back(t[i]); o.push_back(temps + 1); i += len; continue; }
		for (u32 k = 0; k < len; ++k) o.push_back(t[i + k]);
		i += len;
	}
	add_io();
	if (!has_temps) o.insert(o.end(), {0x02000068u, 1u});
	bool saw_ret = false;
	const std::vector<u32> tail = {
		0x0700000Eu, 0x00100032u, rt, 0x00101046u, in_reg, 0x00101FF6u, in_reg,              // div r.xy, vN.xyxx, vN.wwww
		0x0700000Eu, 0x001000C2u, rt, 0x00101406u, in_reg + 1, 0x00101FF6u, in_reg + 1,      // div r.zw, vN1.xxxy, vN1.wwww
		0x08000000u, 0x00100032u, rt, 0x00100046u, rt, 0x80100AE6u, 0x00000041u, rt,         // add r.xy, r.xyxx, -r.zwzz
		0x0700000Eu, 0x00100042u, rt, 0x00101AA6u, in_reg + 1, 0x00101FF6u, in_reg + 1,      // div r.z, vN1.zzzz, vN1.wwww
		0x05000036u, 0x00102072u, 5u, 0x00100246u, rt,                                       // mov o5.xyz, r.xyzx
		0x05000036u, 0x00102082u, 5u, 0x00004001u, 0x3F800000u};                             // mov o5.w, l(1.0)
	for (u32 i = body; i < total;) {
		const u32 op = t[i] & 0x7ff, len = inst_len(t + i);
		if (op == OP_RETC) return false;
		if (op == OP_RET) { o.insert(o.end(), tail.begin(), tail.end()); saw_ret = true; }
		for (u32 k = 0; k < len; ++k) o.push_back(t[i + k]);
		i += len;
	}
	if (!saw_ret) return false;
	o[1] = (u32)o.size();
	shex->data.assign(reinterpret_cast<const u8 *>(o.data()), reinterpret_cast<const u8 *>(o.data()) + o.size() * 4);
	sig_append(*isgn, {{"ACUMV", 0, 0, 3, in_reg, 0xF | (0xF << 8)}, {"ACUMV", 1, 0, 3, in_reg + 1, 0xF | (0xF << 8)}});
	sig_append(*osgn, {{"SV_Target", 5, e[2], 3, 5, e[5]}});
	out = build(c);
	return true;
}
} // namespace dxbc
