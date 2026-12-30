/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Of jittest, where the recompiler's blocks are operations that C runs: each of them, and each row that is done as one, with made-up operands.
// What a row does is worked out here one at a time and in other words, and has to be the same in the registers, the frame, the memory, the clocks
// and where it goes on.

enum { O_MEMORY = 0x4000, O_TIMES = 400, O_PLACES = 24 };
static uint8_t oMemory[O_MEMORY + 8], oReadable[(1 << 20) + 1], oWritable[(1 << 20) + 1];
static uint32_t oTlb[X86_DATA_PAGES + X86_CODE_PAGES][2];
static struct X86jEntry oNear[X86J_LOOKUP], oFar[X86J_LOOKUP];
static struct X86jFrame oFrame;
static bool oRefuses;

static bool oHelper(void) {
	struct X86jFrame* const f = x86jFrame_;
	f->a += 3; f->b ^= f->a; f->c -= f->s; f->s = ~f->s;      // (which are the operations' to give, and not to see again)
	f->last[5][2] = f->a ^ f->b ^ f->c ^ f->s;
	f->left -= 9;
	return oRefuses;
}

// Places in the frame that a block may use, with 4 bytes each
static unsigned oPlace(void) { return (unsigned) offsetof(struct X86jFrame, base) + 4 * any(O_PLACES); }
static uint32_t oValue(void) {
	switch (any(8)) {
	case 0: return any(0xffffffff);
	case 1: return any(0xffffffff) | 0x80000000;
	case 2: return any(4);
	case 3: return ((1 + any(5)) << 12) - 4 + any(8);     // about a page's edge
	default: return any(O_MEMORY + 0x800);
	}
}

static bool oHolds(unsigned cond, uint32_t x, uint32_t y) {
	int64_t const below = (int64_t) x - y, less = (int64_t) (int32_t) x - (int32_t) y;
	bool const is[] = { !below, below != 0, below < 0, below > -1, below < 1, below > 0, less < 0, less > -1, less < 1, less > 0 };
	return is[cond];
}

struct OState { struct X86jFrame f; uint32_t t[3]; uint8_t memory[O_MEMORY + 8]; int out; };

// Does one operation, and says whether it jumps
static bool oDoes(struct OState* s, uint32_t w[16], bool* refused, struct X86jDo const* o, unsigned kind) {
	uint8_t* const frame = (uint8_t*) &s->f;
	uint32_t const b = w[o->b & 15], c = w[o->c & 15], imm = o->imm;
	uint32_t* const d = &w[o->a];
	uint32_t v = 0;
	unsigned const width = 1u << ((kind - JD_CHECKR1) % 3);      // (the memory's kinds are in threes)
	if (kind >= JD_B_EQ && kind <= JD_B_GT) { return oHolds(kind - JD_B_EQ, w[o->a], b); }
	if (kind >= JD_BI_EQ && kind <= JD_BI_GT) { return oHolds(kind - JD_BI_EQ, w[o->a], imm); }
	if (kind >= JD_T_EQ && kind <= JD_T_GT) { *d = oHolds(kind - JD_T_EQ, b, c); return false; }
	if (kind >= JD_TI_EQ && kind <= JD_TI_GT) { *d = oHolds(kind - JD_TI_EQ, b, imm); return false; }
	if (kind >= JD_CHECKR1 && kind <= JD_CHECKW4) {
		uint64_t const last = (uint64_t) *d + width - 1;
		return (kind < JD_CHECKW1 ? oReadable : oWritable)[last / 4096] != 0;
	}
	if ((kind >= JD_RAWL1 && kind <= JD_RAWL4) || (kind >= JD_AT1 && kind <= JD_AT4)) {
		for (unsigned n = width; n--;) { v = v << 8 | s->memory[(kind >= JD_AT1 ? imm : b) + n]; }
		*d = v;
		return false;
	}
	if (kind >= JD_RAWS1 && kind <= JD_RAWS4) {
		for (unsigned n = 0; n < width; n++) { s->memory[b + n] = (uint8_t) (*d >> 8 * n); }
		return false;
	}
	switch (kind) {
	case JD_LOADF: memcpy(d, frame + imm, 4); break;
	case JD_STOREF: memcpy(frame + imm, d, 4); break;
	case JD_STOREI2: frame[o->to] = (uint8_t) imm; frame[o->to + 1] = (uint8_t) (imm >> 8); break;
	case JD_STOREI4: for (unsigned n = 0; n < 4; n++) { frame[o->to + n] = (uint8_t) (imm >> 8 * n); } break;
	case JD_CHANGE_ADD: case JD_CHANGE_AND: case JD_CHANGE_OR: case JD_CHANGE_XOR:
		memcpy(&v, frame + o->to, 4);
		v = kind == JD_CHANGE_ADD ? v + imm : kind == JD_CHANGE_AND ? v & imm : kind == JD_CHANGE_OR ? v | imm : v ^ imm;
		memcpy(frame + o->to, &v, 4);
		break;
	case JD_MOV: *d = b; break;
	case JD_MOVI: *d = imm; break;
	case JD_ADD: *d = c + b; break;
	case JD_SUB: *d = b + ~c + 1; break;
	case JD_AND: *d = ~(~b | ~c); break;
	case JD_OR: *d = ~(~b & ~c); break;
	case JD_XOR: *d = (b | c) - (b & c); break;
	case JD_ADDI: *d = imm + b; break;
	case JD_ANDI: *d = ~(~b | ~imm); break;
	case JD_ORI: *d = ~(~b & ~imm); break;
	case JD_XORI: *d = (b | imm) - (b & imm); break;
	case JD_NOT: *d = 0xffffffff - b; break;
	case JD_SHLI: *d = (uint32_t) ((uint64_t) b * (1ull << o->n)); break;
	case JD_SHRI: *d = (uint32_t) (b / (1ull << o->n)); break;
	case JD_SARI: *d = (uint32_t) (((uint64_t) (b >> 31 ? 0xffffffff : 0) << 32 | b) >> o->n); break;
	case JD_RORI: *d = (uint32_t) (((uint64_t) b << 32 | b) >> o->n); break;
	case JD_SHL: *d = (uint32_t) ((uint64_t) b * (1ull << c % 32)); break;
	case JD_SHR: *d = (uint32_t) (b / (1ull << c % 32)); break;
	case JD_SAR: *d = (uint32_t) (((uint64_t) (b >> 31 ? 0xffffffff : 0) << 32 | b) >> c % 32); break;
	case JD_EXTRACT: *d = (uint32_t) (((uint64_t) b << 32 | c) >> o->n); break;
	case JD_ZERO1: *d = b % 0x100; break;
	case JD_ZERO2: *d = b % 0x10000; break;
	case JD_SIGN1: *d = (b % 0x100 ^ 0x80) - 0x80; break;
	case JD_SIGN2: *d = (b % 0x10000 ^ 0x8000) - 0x8000; break;
	case JD_HIGH: *d = b % 0x10000 / 0x100; break;
	case JD_LOW1: *d = *d - *d % 0x100 + b % 0x100; break;
	case JD_HIGH1: *d = *d - (*d & 0xff00) + b % 0x100 * 0x100; break;
	case JD_LOW2: *d = *d - *d % 0x10000 + b % 0x10000; break;
	case JD_ADDSH: *d = b + c * (1u << o->n); break;
	case JD_ADDF: memcpy(&v, frame + imm, 4); *d = b + v; break;
	case JD_MUL: *d = (uint32_t) ((uint64_t) b * c); break;
	case JD_UMULL: case JD_SMULL: {
		uint64_t const x = c, y = w[o->n];
		uint64_t all = x * y;
		if (kind == JD_SMULL) { all -= (x >> 31 ? y << 32 : 0) + (y >> 31 ? x << 32 : 0); }
		w[o->a] = (uint32_t) all;
		w[o->b] = (uint32_t) (all >> 32);
		break;
	}
	case JD_SWAP: *d = *d << 24 | (*d & 0xff00) << 8 | (*d >> 8 & 0xff00) | *d >> 24; break;
	case JD_TRANSLATE: {
		uint32_t const linear = w[o->a], *const known = oTlb[linear / 4096 % X86_DATA_PAGES];
		if ((linear + o->b) / 4096 != known[0] / 4096 || (known[1] & imm) != imm) { return true; }
		w[J_T0] = known[1] / 4096 * 4096 + linear % 4096;
		break;
	}
	case JD_SAME: {
		uint32_t const* const known = oTlb[X86_DATA_PAGES + imm / 4096 % X86_CODE_PAGES];
		return known[0] != (imm | 1) || known[1] / 4096 != o[1].imm / 4096 || (known[1] & o->a) != o->a;
	}
	case JD_REFUND: s->f.left += (int32_t) imm; break;
	case JD_REFUNDBY: s->f.left += (int32_t) *d; break;
	case JD_REFUNDU: case JD_REFUNDS: {
		uint32_t const is = kind == JD_REFUNDS && *d >> 31 ? ~*d : *d;
		int bits = 3;
		while (bits < 32 && is >> bits) { bits++; }
		s->f.left += 32 - bits - (kind == JD_REFUNDS);
		break;
	}
	case JD_CALL:
		s->f.a = w[J_A] + 3; s->f.b = w[J_B] ^ s->f.a; s->f.c = w[J_R] - w[J_S]; s->f.s = ~w[J_S];
		s->f.last[5][2] = s->f.a ^ s->f.b ^ s->f.c ^ s->f.s;
		w[J_A] = s->f.a; w[J_B] = s->f.b; w[J_R] = s->f.c; w[J_S] = s->f.s;
		s->f.left -= 9;
		*refused = oRefuses;
		break;
	case JD_REFUSED: return *refused;
	case JD_CHARGE: s->f.left -= (int32_t) imm; return s->f.left < 0;
	case JD_JUMP: return true;
	case JD_LOOK: case JD_LOOKFAR: {
		struct X86jEntry const* const e = (kind == JD_LOOK ? oNear : oFar) + w[J_T0] % X86J_LOOKUP;
		return e->ip == w[J_T0] && e->view == imm;
	}
	}
	return false;
}

static struct X86jDo* oLanding(int which) {
	static const enum X86jReason why = J_LOOK;
	struct X86jDo* const first = jPut_(JD_STOREF, J_T0, 0, 0, 0, (uint32_t) offsetof(struct X86jFrame, at));
	jPut_(JD_STOREF, J_T1, 0, 0, 0, (uint32_t) offsetof(struct X86jFrame, how));
	jPut_(JD_STOREF, J_T2, 0, 0, 0, (uint32_t) offsetof(struct X86jFrame, data));
	jPut_(JD_STOREI4, 0, 0, 0, 0, (uint32_t) which)->to = offsetof(struct X86jFrame, moved);
	jPut_(JD_LEAVE, 0, 0, 0, 0, why);
	return first;
}

// Says how often the row was gone through to its end, or -1 when it did something else
// (needs: the registers it counts on. Without them it isn't that row, and has to do the same all the same)
static int oRow(const uint8_t* kinds, const uint8_t* needs, unsigned count, const void* asOne, const char* name) {
	static struct OState want, got;
	static struct X86jDo ops[256];
	int whole = 0;
	bool memoryIn = false, checked = false;
	unsigned raw = count;
	bool const leaves = kinds[count - 1] == JD_LEAVE;
	for (unsigned n = 0; n < count; n++) {
		bool const isRaw = kinds[n] >= JD_RAWL1 && kinds[n] <= JD_RAWS4;
		memoryIn |= isRaw;
		checked |= (kinds[n] >= JD_CHECKR1 && kinds[n] <= JD_CHECKW4);
		raw = isRaw && raw == count ? n : raw;
	}
	for (unsigned time = 0; time < O_TIMES; time++) {
		memset(&want, 0, sizeof(want));
		for (unsigned n = 0; n < sizeof(oMemory); n += 4) { uint32_t const v = any(0xffffffff); memcpy(oMemory + n, &v, 4); }
		for (unsigned n = 0; n < X86_DATA_PAGES + X86_CODE_PAGES; n++) {
			uint32_t const page = any(8) ? n % (n < X86_DATA_PAGES ? X86_DATA_PAGES : X86_CODE_PAGES) + (n < X86_DATA_PAGES ? 0 : X86_CODE_PAGES) : any(1 << 20);
			oTlb[n][0] = page << 12 | 1;
			oTlb[n][1] = any(6) << 12 | (any(4) ? 0xfff : any(0x1000)) | 1;
		}
		for (unsigned n = 0; n <= 1 << 20; n = n < 20 || n >= (1 << 20) - 1 ? n + 1 : (1 << 20) - 1) {
			oReadable[n] = n >= O_MEMORY >> 12 || !any(8);
			oWritable[n] = n >= O_MEMORY >> 12 || !any(8);
		}
		struct X86jFrame f = { .ram = oMemory, .readable = oReadable, .writable = oWritable, .tlb = oTlb, .lookup = oNear, .far = oFar, .left = (int32_t) any(2000) };
		for (unsigned n = 0; n < 8; n++) { f.r[n] = oValue(); }
		f.a = oValue(); f.b = oValue(); f.c = oValue(); f.s = oValue();
		for (unsigned n = 0; n < O_PLACES; n++) { uint32_t const v = oValue(); memcpy((uint8_t*) f.base + 4 * n, &v, 4); }
		oRefuses = any(2);
		// The row, with a first operation as a block has it, that sets what isn't given
		bool const fits = any(4);
		j_.e.start = j_.e.p = (uint8_t*) ops;
		j_.e.end = (uint8_t*) (ops + 256);
		uint32_t w[16] = { 0 };
		memcpy(w, f.r, sizeof(f.r));
		w[J_A] = f.a; w[J_B] = f.b; w[J_R] = f.c; w[J_S] = f.s;
		jPut_(JD_DATA, 0, 0, 0, 0, 0);
		unsigned lead = 1;
		for (int t = J_T0; t <= J_T2; t++, lead++) { w[t] = memoryIn && !checked ? any(O_MEMORY / 2) : oValue(); jPut_(JD_MOVI, t, 0, 0, 0, w[t]); }
		jPut_(JD_DATA, 0, 0, 0, 0, 0);            // (that no row goes over)
		lead++;
		uint8_t* sites[J_LONGEST];
		uint32_t page = 0;                        // (SAME's)
		uint32_t const known = w[J_T0];
		for (unsigned n = 0; n < count; n++) {
			unsigned const kind = kinds[n];
			bool const check = kind >= JD_CHECKR1 && kind <= JD_CHECKW4, address = memoryIn && n < raw && !check;
			int const a = check || address || kind == JD_TRANSLATE ? J_T0 : (int) any(J_S + 1), b = address && (!checked || any(2)) ? J_T0 : (int) any(J_S + 1), c = (int) any(J_S + 1);
			uint32_t const imm = address && !checked ? any(O_MEMORY / 2 - 4) : kind == JD_LEAVE ? J_LOOK : any(4) ? oValue() : w[a];
			struct X86jDo* o;
			if (kind >= JD_RAWL1 && kind <= JD_RAWS4) { o = jPut_(kind, a, J_T0, 0, 0, 0); }
			else if (kind == JD_LOADF || kind == JD_STOREF || kind == JD_ADDF) { o = jPut_(kind, a, b, 0, 0, oPlace()); }
			else if (kind >= JD_AT1 && kind <= JD_AT4) { o = jPut_(kind, a, 0, 0, 0, any(O_MEMORY)); }
			else if (kind == JD_STOREI2 || (kind >= JD_STOREI4 && kind <= JD_CHANGE_XOR)) { unsigned const at = oPlace(); (o = jPut_(kind, 0, 0, 0, 0, imm))->to = (int16_t) at; }
			else if (kind == JD_UMULL || kind == JD_SMULL) { o = jPut_(kind, a, (a + 1 + (int) any(J_S)) % (J_S + 1), c, any(J_S + 1), 0); }
			else if (kind == JD_ADDSH) { o = jPut_(kind, a, b, c, any(4), 0); }
			else if (kind >= JD_SHLI && kind <= JD_RORI) { o = jPut_(kind, a, b, 0, 1 + any(31), 0); }
			else if (kind == JD_EXTRACT) { o = jPut_(kind, a, b, c, 1 + any(31), 0); }
			else if (kind == JD_TRANSLATE) { o = jPut_(kind, a, (1 << any(3)) - 1, 0, 0, any(2) ? 0 : 1u << any(12)); }
			else if (kind == JD_SAME) { page = (X86_CODE_PAGES + any(X86_CODE_PAGES)) << 12; o = jPut_(kind, any(2) ? 0 : 1 << any(8), 0, 0, 0, page);
				if (any(8)) { oTlb[X86_DATA_PAGES + (page >> 12) % X86_CODE_PAGES][0] = page | 1; } }
			else if (kind == JD_DATA && n && kinds[n - 1] == JD_SAME) { o = jPut_(kind, 0, 0, 0, 0, any(4) ? oTlb[X86_DATA_PAGES + (page >> 12) % X86_CODE_PAGES][1] & 0xfffff000 : any(1 << 20) << 12); }
			else if (kind == JD_CHARGE || kind == JD_REFUND) { o = jPut_(kind, 0, 0, 0, 0, any(2) ? any(2000) : (uint32_t) f.left - 1 + any(3)); }
			else if (kind == JD_CALL) { o = jPut_(kind, (int) any(J_CALLS), 0, 0, 0, 0); }
			else if (kind == JD_LOOK || kind == JD_LOOKFAR) { o = jPut_(kind, 0, 0, 0, 0, any(3)); }
			else { o = jPut_(kind, a, b, c, 0, imm); if (kind == JD_JUMP || (kind >= JD_B_EQ && kind <= JD_BI_GT) || kind == JD_REFUSED || check) { o->to = 0; } }
			if (fits && needs) {
				o->a = needs[n] & A0 ? J_T0 : needs[n] & A1 ? J_T1 : o->a;
				o->b = needs[n] & B0 ? J_T0 : needs[n] & B1 ? J_T1 : o->b;
			}
			sites[n] = jSite_(o);
		}
		oLanding(-1);
		for (unsigned n = 0; n < count; n++) {
			unsigned const kind = kinds[n];
			bool const jumps = (kind >= JD_CHECKR1 && kind <= JD_CHECKW4) || (kind >= JD_TRANSLATE && kind <= JD_BI_GT) || kind == JD_REFUSED || kind == JD_CHARGE || kind == JD_JUMP;
			if (jumps) { jHere(sites[n]); }
			uint8_t* const here = j_.e.p;
			oLanding((int) n);
			if (kind == JD_LOOK || kind == JD_LOOKFAR) {
				struct X86jEntry* const e = (kind == JD_LOOK ? oNear : oFar) + known % X86J_LOOKUP;
				*e = (struct X86jEntry) { .ip = any(4) ? known : ~known, .view = any(3), .code = (uint64_t) (uintptr_t) here };
			}
		}
		struct X86jDo* const row = ops + lead;
		want.f = f;
		memcpy(want.memory, oMemory, sizeof(oMemory));
		bool refused = false;
		int out = -1;
		for (unsigned n = 0; n < count && out < 0; n++) { out = oDoes(&want, w, &refused, row + n, kinds[n]) ? (int) n : -1; }
		whole += out < 0 || out == (int) count - 1;
		memcpy(want.f.r, w, sizeof(want.f.r));
		memcpy(want.f.t, w + J_T0, sizeof(want.f.t));
		want.f.a = w[J_A]; want.f.b = w[J_B]; want.f.c = w[J_R]; want.f.s = w[J_S];
		if (!leaves || out >= 0) {
			want.f.at = w[J_T0]; want.f.how = w[J_T1]; want.f.data = w[J_T2];
			want.f.moved = (uint32_t) out;
		}
		for (unsigned pass = 0; pass < 1u + (asOne != NULL); pass++) {
			if (pass) {
				jFlush(j_.e.start, j_.e.p);
				if (row->run != asOne && (fits || jFits_(row, needs, count))) { printf("%s isn't made one\n", name); return -1; }
			}
			oFrame = f;
			memcpy(got.memory, oMemory, sizeof(oMemory));
			oFrame.ram = got.memory;
			enum X86jReason const why = jRun_((uint8_t*) ops);
			oFrame.ram = f.ram;
			if (why != J_LOOK || memcmp(&oFrame, &want.f, sizeof(oFrame)) || memcmp(got.memory, want.memory, sizeof(oMemory))) {
				printf("%s, %s: time %u goes out at %d, not %d\n", name, pass ? "as one" : "one at a time", time, (int) oFrame.moved, out);
				return -1;
			}
		}
	}
	return whole;
}

static unsigned long operations(void) {
	static const char* const names[] = {
#define X(N) #N,
		J_DOES(X)
#undef X
	};
	static const struct { uint8_t count, of[J_LONGEST], needs[J_LONGEST]; } rows[] = {
#define X(...) { JR_COUNT(__VA_ARGS__), { JR_KINDS(__VA_ARGS__) }, { JR_NEEDS(__VA_ARGS__) } },
		J_ROWS(X)
#undef X
	};
	unsigned long bad = 0, never = 0;
	void* helpers[J_CALLS];
	bool (*const helper)(void) = oHelper;
	for (unsigned n = 0; n < J_CALLS; n++) { memcpy(&helpers[n], &helper, sizeof(helper)); }
	jStubs(helpers);
	struct X86jFrame* const own = x86jFrame_;
	x86jFrame_ = &oFrame;
	memset(oReadable, 1, sizeof(oReadable));
	memset(oWritable, 1, sizeof(oWritable));
	seed = 1;
	for (unsigned k = 0; k < JD_KINDS; k++) {
		if (k != JD_LEAVE && k != JD_DATA) {
			uint8_t const of[2] = { (uint8_t) k, JD_DATA };
			int const whole = oRow(of, NULL, k == JD_SAME ? 2 : 1, NULL, names[k]);
			bad += whole < 0;
			never += !whole;
		}
	}
	for (unsigned r = 0; r < sizeof(rows) / sizeof(*rows); r++) {
		char name[160] = "";
		for (unsigned n = 0; n < rows[r].count; n++) { strcat(strcat(name, n ? " " : ""), names[rows[r].of[n]]); }
		int const whole = oRow(rows[r].of, rows[r].needs, rows[r].count, jLabels_[JD_KINDS + r], name);
		bad += whole < 0;
		if (!whole) { printf("%s is never gone through\n", name); never++; }
	}
	printf("%u operations and %u rows of them, %u times each: %lu differ, %lu never gone through\n", (unsigned) JD_KINDS - 2, (unsigned) (sizeof(rows) / sizeof(*rows)), (unsigned) O_TIMES, bad, never);
	x86jFrame_ = own;
	return bad + never;
}
