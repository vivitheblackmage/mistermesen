// snes_crc: the MiSTer SNES core's per-frame netplay CRC, from the whole core
// in Verilator (the MiSTer project's SNES_MiSTer/sim), for a ROM and an input
// file. The ground truth for Mesen's copy of that CRC (SPEC 6, M5s).
//
//   snes_crc ROM --frames N [--pad FILE] [--dump F,F,... DIR]
//
// One machine with the core's netplay module (rtl/netplay.sv) and a fake HPS
// that arms it, writes INPUT[f] from the input file and reads the CRC ring:
// the CRC each frame gets on a MiSTer in a session with those inputs.
//   --pad FILE   lines "frame p1 p2" (decimal, hex, hex): INPUT[frame] and
//                every later frame, until the next line (netplay frame numbers:
//                INPUT[k] is applied at tick k, frame 0 runs from the reset)
//   --trace F0 F1 FILE   the bus in frames F0..F1 (the timing against Mesen's
//                MNP_BUSLOG): "W frame line dot clk addr data clock" a B-bus
//                write by the CPU (PAWR_N falling), "H ..." one by DMA or HDMA,
//                "A ..." a CPU write to $4200-$43FF, "M ..." a WRAM write (by
//                the CPU or DMA), "P ..." a read of the APU ports, "R ... 1|0"
//                the WRAM refresh starting or ending, "E ... addr data" a DMA
//                or HDMA read on the A bus, "D ..."
//                DMA starting or ending, "N ..." the CPU taking an NMI
//   --wram F0 F1 DIR   WRAM and OAM at ticks F0..F1 (as frame F starts) as DIR/wram_F.bin,
//                DIR/oam_F.bin (OAM's 256 words, then its 32-byte high table)
//   --save-at F,... FILE   the whole machine and this program's state as frame F
//                starts (FILE.F and FILE.F.state); --restore FILE.F goes on from there
//   --vectors FILE   every CPU read of $00FFE0-$00FFFF (an interrupt taken):
//                "V frame line dot addr clock"
//   --cputrace   with --trace, every CPU read and write too: "B frame line dot
//                clk r|w addr data clock" (the address as the access starts,
//                the data as it ends)
//   --smptrace FILE   with --trace, the SMP's bus cycles in those frames: "S m
//                clock addr r|w data" (m its cycle since reset, clock the
//                emulated clock its CE_F edge comes at); all of the first 3000,
//                then those on its I/O registers $00F0-$00FF; "C clock clk_sum"
//                for the first 40 clocks
//   --smpphase P  after --restore: the SMP's clock enables are counted from
//                reset (the save does not keep the count), so give the phase
//                (0-3) that puts the SMP's RAM slot on SUBSTEP 3: the one
//                whose log shows the sound program's port reads; "any":
//                I/O register cycles of every phase, the phase last
//   --dump F,... DIR   every dot edge the module hashes in those frames, as
//                DIR/core_F.bin (records of u16 line, u16 dot, u16 colour,
//                u16 1 = rising edge), for tools/snes_crc/compare.py
//
// Prints per tick k: "tick k wram <fnv64> aram <fnv64>" (WRAM and ARAM when frame k starts), per
// frame f: "crc f <the module's CRC> <this program's model of it>".
//
// It reuses snes_sim.cpp (the Machine and its memories) as it is: nothing in
// the MiSTer project is changed. Build: make -C tools/snes_crc.
#define main snes_sim_main
#include SNES_SIM_CPP
#undef main
#include "Vsim_top___024root.h"

static uint32_t crc_table[256];

static void crc_init()
{
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
		crc_table[i] = c;
	}
}

static uint32_t crc_byte(uint32_t c, uint8_t d) { return (c >> 8) ^ crc_table[(c ^ d) & 0xFF]; }

// rtl/netplay.sv crc_joy(): {p1[7:0]}, {p2[3:0], p1[11:8]}, {p2[11:4]}
static uint32_t crc_joy(uint16_t p1, uint16_t p2)
{
	uint32_t c = crc_byte(0xFFFFFFFFu, p1 & 0xFF);
	c = crc_byte(c, (uint8_t)(((p2 & 0xF) << 4) | ((p1 >> 8) & 0xF)));
	return crc_byte(c, (uint8_t)((p2 >> 4) & 0xFF));
}

struct Pad { uint32_t frame; uint16_t p1, p2; };

int main(int argc, char **argv)
{
	Verilated::commandArgs(argc, argv);
	crc_init();
	if (argc < 2) {
		fprintf(stderr, "usage: %s rom --frames N [--pad FILE] [--dump F,F,... DIR]\n", argv[0]);
		return 2;
	}
	int frames = 60;
	const char *pad_path = nullptr;
	std::set<uint32_t> dumps;
	std::string dump_dir;
	uint32_t tr0 = 1, tr1 = 0, wr0 = 1, wr1 = 0;
	std::string wram_dir;
	FILE *trace = nullptr;
	std::set<uint32_t> save_frames;
	const char *save_path = nullptr, *restore_path = nullptr;
	bool cputrace = false;
	FILE *vectors = nullptr;
	FILE *smptrace = nullptr;
	uint32_t smp_cs_prev = 0, smp_ce_n = 0;
	bool smp_any = false;
	uint8_t vec_rd_prev = 1;
	uint32_t vec_addr = 0;
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--pad") && i + 1 < argc) pad_path = argv[++i];
		else if (!strcmp(argv[i], "--trace") && i + 3 < argc) {
			tr0 = (uint32_t)atoi(argv[++i]); tr1 = (uint32_t)atoi(argv[++i]);
			trace = fopen(argv[++i], "w");
		}
		else if (!strcmp(argv[i], "--wram") && i + 3 < argc) {
			wr0 = (uint32_t)atoi(argv[++i]); wr1 = (uint32_t)atoi(argv[++i]); wram_dir = argv[++i];
		}
		else if (!strcmp(argv[i], "--save-at") && i + 2 < argc) {
			for (char *t = strtok(argv[++i], ","); t; t = strtok(nullptr, ",")) save_frames.insert((uint32_t)atoi(t));
			save_path = argv[++i];
		}
		else if (!strcmp(argv[i], "--restore") && i + 1 < argc) restore_path = argv[++i];
		else if (!strcmp(argv[i], "--cputrace")) cputrace = true;
		else if (!strcmp(argv[i], "--smptrace") && i + 1 < argc) smptrace = fopen(argv[++i], "w");
		else if (!strcmp(argv[i], "--smpphase") && i + 1 < argc) {
			if (!strcmp(argv[++i], "any")) smp_any = true;
			else smp_ce_n = (uint32_t)atoi(argv[i]) & 3;
		}
		else if (!strcmp(argv[i], "--vectors") && i + 1 < argc) { vectors = fopen(argv[++i], "w"); if (vectors) setvbuf(vectors, nullptr, _IOLBF, 0); }
		else if (!strcmp(argv[i], "--dump") && i + 2 < argc) {
			for (char *t = strtok(argv[++i], ","); t; t = strtok(nullptr, ",")) dumps.insert((uint32_t)atoi(t));
			dump_dir = argv[++i];
		}
	}

	std::vector<Pad> pads;
	if (pad_path) {
		FILE *f = fopen(pad_path, "r");
		if (!f) { perror(pad_path); return 2; }
		unsigned fr, a, b;
		while (fscanf(f, "%u %x %x", &fr, &a, &b) == 3) pads.push_back({fr, (uint16_t)(a & 0xFFF), (uint16_t)(b & 0xFFF)});
		fclose(f);
	}
	auto input_of = [&](uint32_t f, uint16_t *p1, uint16_t *p2) {
		*p1 = 0; *p2 = 0;
		for (const Pad &p : pads) if (p.frame <= f) { *p1 = p.p1; *p2 = p.p2; }
	};

	// the ROM as snes_sim reads it (a copier header skipped)
	std::vector<uint8_t> file, rom;
	{
		FILE *f = fopen(argv[1], "rb");
		if (!f) { perror(argv[1]); return 2; }
		uint8_t buf[65536]; size_t n;
		while ((n = fread(buf, 1, sizeof buf, f)) > 0) file.insert(file.end(), buf, buf + n);
		fclose(f);
	}
	size_t skip = (file.size() & 512) ? 512 : 0;
	rom.assign(file.begin() + skip, file.end());
	Cart cart = detect(rom.data(), (uint32_t)rom.size());
	fprintf(stderr, "%s: %s, rom_type %02x, %s\n", argv[1], cart.kind, cart.rom_type, cart.pal ? "PAL" : "NTSC");

	Machine m(rom, cart);
	Vsim_top *t = m.top.get();
	t->np_enable = 1;
	t->eval();
	for (int i = 0; i < 2000; i++) m.step();
	t->reset = 0;

	// the fake HPS (SPEC 4, 10.3): one side of a session, INPUT straight from the file
	const uint8_t sess = 0x5A;
	auto rd = [&](uint32_t off) { auto it = m.ddr.find(NP_BASE + off); return it == m.ddr.end() ? 0ULL : it->second; };
	auto wr = [&](uint32_t off, uint64_t v) { m.ddr[NP_BASE + off] = v; };
	auto input_word = [&](uint32_t f, uint16_t p1, uint16_t p2) {
		uint64_t hi = ((uint64_t)(f & 0xFFF) << 20) | ((uint64_t)sess << 12) | (p2 & 0xFFF);
		uint64_t lo = ((uint64_t)(f & 0xFFF) << 20) | ((uint64_t)sess << 12) | (p1 & 0xFFF);
		return (hi << 32) | lo;
	};
	int phase = 0;
	uint64_t t_armed = 0;
	uint32_t next_input = 0, next_crc = 0;
	std::map<uint32_t, uint32_t> crcs;

	// a model of the module's hashing from the core's outputs, as rtl/netplay.sv
	// sees them on each emulated edge: the dot edges of every frame, for --dump
	// and as a check that this program reads the module right
	bool vbl_prev = false, dot_prev = false, live = false;
	uint32_t model = 0, model_frame = 0;      // the frame being hashed
	std::map<uint32_t, uint32_t> models;
	FILE *dump = nullptr;
	uint64_t samples = 0;

	{
		uint16_t p1, p2;
		input_of(0, &p1, &p2);
		model = crc_joy(p1, p2);   // CRC[0]: frame 0 hashes only its input
	}
	auto *root = t->rootp;
	uint8_t pawr_prev = 1, cpuwr_prev = 1, dma_prev = 0, nmi_prev = 0, pard_prev = 1, ref_prev = 0, cpurd_prev = 1;
	uint32_t dma_rd_addr = 0, cpu_addr = 0;
	uint8_t cpu_rd_prev = 1, cpu_wr_prev = 1;
	uint8_t irq_prev = 0;
	bool save_now = false;
	uint64_t emu_clock = 0;   // emulated clocks since RESET_N rose (the trace's last column)
	// this program's own state next to the machine's (--save-at, --restore)
	auto state_io = [&](FILE *f, bool w) {
		auto io = [&](void *p, size_t n) { if (w) fwrite(p, 1, n, f); else if (fread(p, 1, n, f) != n) { fprintf(stderr, "short state file\n"); exit(2); } };
		io(&phase, sizeof phase); io(&t_armed, sizeof t_armed); io(&next_input, sizeof next_input); io(&next_crc, sizeof next_crc);
		io(&vbl_prev, sizeof vbl_prev); io(&dot_prev, sizeof dot_prev); io(&live, sizeof live); io(&model, sizeof model);
		io(&model_frame, sizeof model_frame); io(&samples, sizeof samples); io(&emu_clock, sizeof emu_clock);
		io(&pawr_prev, 1); io(&cpuwr_prev, 1); io(&dma_prev, 1); io(&nmi_prev, 1); io(&pard_prev, 1); io(&ref_prev, 1); io(&cpurd_prev, 1);
		io(&m.ddr_wait, sizeof m.ddr_wait); io(&m.rng, sizeof m.rng);
		uint32_t n = (uint32_t)m.ddr.size();
		io(&n, sizeof n);
		if (w) for (auto &kv : m.ddr) { uint32_t a = kv.first; uint64_t v = kv.second; io(&a, sizeof a); io(&v, sizeof v); }
		else { m.ddr.clear(); for (uint32_t i = 0; i < n; i++) { uint32_t a; uint64_t v; io(&a, sizeof a); io(&v, sizeof v); m.ddr[a] = v; } }
		n = (uint32_t)models.size();
		io(&n, sizeof n);
		if (w) for (auto &kv : models) { uint32_t a = kv.first, v = kv.second; io(&a, sizeof a); io(&v, sizeof v); }
		else { models.clear(); for (uint32_t i = 0; i < n; i++) { uint32_t a, v; io(&a, sizeof a); io(&v, sizeof v); models[a] = v; } }
	};
	if (restore_path) {
		m.restore(restore_path);
		FILE *f = fopen((std::string(restore_path) + ".state").c_str(), "rb");
		if (!f) { perror(restore_path); return 2; }
		state_io(f, false);
		fclose(f);
		fprintf(stderr, "restored at frame %u\n", model_frame);
	}
	uint64_t max_cycles = (uint64_t)(frames + 6) * 400000ULL;
	while (m.cycle < max_cycles) {
		// what the module sees at this edge (outputs settled after the last one)
		bool gate = t->emu_clk_en;
		if (gate && t->np_state == 3) {
			bool vbl = !t->vblank_n, dot = t->dotclk;
			bool tick = vbl && !vbl_prev && t->reset_n_out;
			if (tick) {
				// frame model_frame ends, the next starts with its input
				if (live || model_frame == 0) models[model_frame] = model;
				if (dump) { fclose(dump); dump = nullptr; }
				printf("tick %u wram %016llx aram %016llx\n", model_frame + 1,
				       (unsigned long long)fnv(FNV0, m.wram.data(), m.wram.size()),
				       (unsigned long long)fnv(FNV0, m.aram.data(), m.aram.size()));
				model_frame++;
				if (save_path && save_frames.count(model_frame)) save_now = true;
				if (model_frame >= wr0 && model_frame <= wr1) {
					char path[1024];
					snprintf(path, sizeof path, "%s/wram_%u.bin", wram_dir.c_str(), model_frame);
					if (FILE *f = fopen(path, "wb")) { fwrite(m.wram.data(), 1, m.wram.size(), f); fclose(f); }
					// and OAM as the CPU sees it (544 bytes: 256 words, then the 32-byte high table)
					snprintf(path, sizeof path, "%s/oam_%u.bin", wram_dir.c_str(), model_frame);
					if (FILE *f = fopen(path, "wb")) {
						for (int w = 0; w < 256; w++) {
							uint16_t v = root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__oam__DOT__mem[w];
							fputc(v & 0xFF, f); fputc(v >> 8, f);
						}
						for (int b = 0; b < 32; b++) fputc(root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__hoam__DOT__ram__DOT__ram__DOT__mem[b], f);
						fclose(f);
					}
				}
				uint16_t p1, p2;
				input_of(model_frame, &p1, &p2);
				model = crc_joy(p1, p2);
				live = true;
				samples = 0;
				if (dumps.count(model_frame)) {
					char path[1024];
					snprintf(path, sizeof path, "%s/core_%u.bin", dump_dir.c_str(), model_frame);
					dump = fopen(path, "wb");
				}
			} else if (dot != dot_prev && live) {
				uint16_t c = (uint16_t)(((t->b >> 3) << 10) | ((t->g >> 3) << 5) | (t->r >> 3));
				model = crc_byte(crc_byte(model, c & 0xFF), c >> 8);
				samples++;
				if (dump) {
					uint16_t rec[4] = { root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__v_cnt,
					                    root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__h_cnt, c, (uint16_t)(dot ? 1 : 0) };
					fwrite(rec, sizeof rec, 1, dump);
				}
			}
			vbl_prev = vbl;
			dot_prev = dot;
		} else if (gate) {
			vbl_prev = !t->vblank_n;
			dot_prev = t->dotclk;
		}
		if (gate && t->reset_n_out) emu_clock++;
		// --smptrace: DSP.vhd's CEGen pulses CE at the falling edge where its
		// CLK_SUM wraps; SUBSTEP counts CEs from reset; SUBSTEP 3 is the SMP's
		// RAM slot (RS_SMP: the ARAM bus holds SMP_A), and the rising edge with
		// CE in it (SMP_EN_F) ends the SPC700's cycle (its RDY)
		if (gate && smptrace) {
			uint32_t cs = root->sim_top__DOT__main__DOT__SNES__DOT__dsp__DOT__cegen__DOT__n22898_clk_sum;
			if (!t->reset_n_out) smp_ce_n = 0;
			else {
				if (emu_clock <= 40) fprintf(smptrace, "C %llu %u\n", (unsigned long long)emu_clock, cs);
				if (cs < smp_cs_prev) {
					if (((smp_ce_n & 3) == 3 || smp_any) && model_frame >= tr0 && model_frame <= tr1) {
						uint32_t mc = smp_ce_n >> 2;
						uint16_t a = t->aram_addr;
						bool w = !t->aram_we_n;
						uint8_t d = w ? t->aram_d : root->sim_top__DOT__main__DOT__SNES__DOT__smp__DOT__spc700_d_in;
						if (smp_any) {
							if ((a & 0xFFF0) == 0x00F0)
								fprintf(smptrace, "S %u %llu %04x %c %02x %u\n", mc, (unsigned long long)emu_clock, a, w ? 'w' : 'r', d, smp_ce_n & 3);
						} else if (mc < 3000 || (a & 0xFFF0) == 0x00F0)
							fprintf(smptrace, "S %u %llu %04x %c %02x\n", mc, (unsigned long long)emu_clock, a, w ? 'w' : 'r', d);
					}
					smp_ce_n++;
				}
			}
			smp_cs_prev = cs;
		}
		// --vectors: every CPU read of the vector table, all frames
		if (gate && vectors) {
			uint8_t rd = root->sim_top__DOT__main__DOT__CPURD_N, dma = root->sim_top__DOT__main__DOT__SNES__DOT__cpu__DOT__dma_active;
			uint32_t ca = root->sim_top__DOT__main__DOT__CA;
			if (!dma && !rd && vec_rd_prev) vec_addr = ca;
			if (!dma && rd && !vec_rd_prev && (vec_addr & 0xFFFFE0) == 0x00FFE0)
				fprintf(vectors, "V %u %u %u %06x %llu\n", model_frame, root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__v_cnt,
				        root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__h_cnt, vec_addr, (unsigned long long)emu_clock);
			vec_rd_prev = rd;
		}
		if (gate && trace && model_frame >= tr0 && model_frame <= tr1) {
			unsigned v = root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__v_cnt, h = root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__h_cnt;
			unsigned ck = root->sim_top__DOT__main__DOT__SNES__DOT__ppu__DOT__clk_cnt;
			uint8_t pawr = root->sim_top__DOT__main__DOT__PAWR_N, cpuwr = root->sim_top__DOT__main__DOT__CPUWR_N;
			uint8_t dma = root->sim_top__DOT__main__DOT__SNES__DOT__cpu__DOT__dma_active;
			uint8_t nmi = root->sim_top__DOT__main__DOT__SNES__DOT__cpu__DOT__p65c816__DOT__nmi_active;
			uint32_t ca = root->sim_top__DOT__main__DOT__CA;
			if (!pawr && pawr_prev)
				fprintf(trace, "%c %u %u %u %u 21%02x %02x %llu\n", dma ? 'H' : 'W', model_frame, v, h, ck, root->sim_top__DOT__main__DOT__PA,
				        root->sim_top__DOT__main__DOT__DO, (unsigned long long)emu_clock);
			if (!cpuwr && cpuwr_prev && (ca & 0x40FE00) == 0x004200)
				fprintf(trace, "A %u %u %u %u %04x %02x %llu\n", model_frame, v, h, ck, ca & 0xFFFF, root->sim_top__DOT__main__DOT__DO, (unsigned long long)emu_clock);
			if (dma != dma_prev) fprintf(trace, "D %u %u %u %u %u %llu\n", model_frame, v, h, ck, dma, (unsigned long long)emu_clock);
			if (nmi && !nmi_prev) fprintf(trace, "N %u %u %u %u %llu\n", model_frame, v, h, ck, (unsigned long long)emu_clock);
			// WRAM written on this edge (as Machine::step writes it)
			if (!t->wram_ce_n && !t->wram_we_n && t->sysclkf_ce)
				fprintf(trace, "M %u %u %u %u %05x %02x %llu\n", model_frame, v, h, ck, t->wram_addr, t->wram_d, (unsigned long long)emu_clock);
			uint8_t pard = root->sim_top__DOT__main__DOT__PARD_N;
			if (!pard && pard_prev && (root->sim_top__DOT__main__DOT__PA & 0xC0) == 0x40)
				fprintf(trace, "P %u %u %u %u 21%02x 00 %llu\n", model_frame, v, h, ck, root->sim_top__DOT__main__DOT__PA, (unsigned long long)emu_clock);
			// DMA and HDMA reads on the A bus: the address when the read starts, the
			// data when it ends
			uint8_t cpurd = root->sim_top__DOT__main__DOT__CPURD_N;
			if (dma && !cpurd && cpurd_prev) dma_rd_addr = ca;
			if (dma && cpurd && !cpurd_prev)
				fprintf(trace, "E %u %u %u %u %06x %02x %llu\n", model_frame, v, h, ck, dma_rd_addr, root->sim_top__DOT__main__DOT__DI, (unsigned long long)emu_clock);
			cpurd_prev = cpurd;
			// every CPU access (--cputrace): CPURD_N or CPUWR_N low while no DMA runs
			if (cputrace) {
				if (!dma && !cpurd && cpu_rd_prev) cpu_addr = ca;
				if (!dma && cpurd && !cpu_rd_prev)
					fprintf(trace, "B %u %u %u %u r %06x %02x %llu\n", model_frame, v, h, ck, cpu_addr, root->sim_top__DOT__main__DOT__DI, (unsigned long long)emu_clock);
				if (!cpuwr && cpu_wr_prev)
					fprintf(trace, "B %u %u %u %u w %06x %02x %llu\n", model_frame, v, h, ck, ca, root->sim_top__DOT__main__DOT__DO, (unsigned long long)emu_clock);
				cpu_rd_prev = cpurd; cpu_wr_prev = cpuwr;
				// the CPU's IRQ input as P65C816.vhd samples it (IRQ_ACTIVE: IRQ_N low, I clear)
				uint8_t irq = root->sim_top__DOT__main__DOT__SNES__DOT__cpu__DOT__p65c816__DOT__irq_active;
				if (irq != irq_prev) fprintf(trace, "I %u %u %u %u %u %llu\n", model_frame, v, h, ck, irq, (unsigned long long)emu_clock);
				irq_prev = irq;
			}
			// the WRAM refresh stalling the CPU (REFRESHED)
			uint8_t ref = t->refresh;
			if (ref != ref_prev) fprintf(trace, "R %u %u %u %u %u %llu\n", model_frame, v, h, ck, ref, (unsigned long long)emu_clock);
			pawr_prev = pawr; cpuwr_prev = cpuwr; dma_prev = dma; nmi_prev = nmi; pard_prev = pard; ref_prev = ref;
		}
		m.step();
		if (save_now) {
			save_now = false;
			std::string sp = std::string(save_path) + "." + std::to_string(model_frame);
			m.save(sp.c_str());
			FILE *f = fopen((sp + ".state").c_str(), "wb");
			if (f) { state_io(f, true); fclose(f); }
			fprintf(stderr, "saved at frame %u\n", model_frame);
		}

		if (m.cycle % 64) continue;
		if (phase == 0) {
			if (rd(OFF_MAGIC) != NP_MAGIC) continue;
			for (uint32_t i = 0; i < 256; i++) {
				wr(OFF_LOCAL + i * 8, 0xFFFF000000000000ULL);
				wr(OFF_CRC + i * 8, 0xFFFF000000000000ULL);
				wr(OFF_INPUT + i * 8, 0xFFFF000000000000ULL);
			}
			wr(OFF_CTRL, (CTRL_MAGIC << 32) | ((uint64_t)sess << 8) | 1);
			phase = 1;
			t_armed = m.cycle;
			continue;
		}
		if (phase == 1) {
			if (m.cycle - t_armed < 20000) continue;
			for (; next_input < 200; next_input++) {
				uint16_t p1, p2;
				input_of(next_input, &p1, &p2);
				wr(OFF_INPUT + (next_input & 0xFF) * 8, input_word(next_input, p1, p2));
			}
			wr(OFF_CTRL, (CTRL_MAGIC << 32) | ((uint64_t)sess << 8) | 3);
			phase = 2;
			continue;
		}
		// keep INPUT 200 frames ahead of the module (the ring has 256)
		while (next_input < t->np_frame + 200) {
			uint16_t p1, p2;
			input_of(next_input, &p1, &p2);
			wr(OFF_INPUT + (next_input & 0xFF) * 8, input_word(next_input, p1, p2));
			next_input++;
		}
		for (;;) {
			uint64_t w = rd(OFF_CRC + (next_crc & 0xFF) * 8);
			uint32_t hi = (uint32_t)(w >> 32), lo = (uint32_t)w;
			uint32_t tag = next_crc & 0xFFFF;
			if ((hi >> 16) != tag || (lo >> 16) != tag) break;
			uint32_t c = ((hi & 0xFFFF) << 16) | (lo & 0xFFFF);
			crcs[next_crc] = c;
			auto it = models.find(next_crc);
			printf("crc %u %08x %08x%s\n", next_crc, c, it == models.end() ? 0 : it->second,
			       it != models.end() && it->second == c ? "" : " MODEL DIFFERS");
			fflush(stdout);
			next_crc++;
		}
		if (t->np_error || t->np_state == 4) { printf("FAIL: netplay error %02x\n", t->np_error); return 1; }
		if (next_crc > (uint32_t)frames) break;
	}
	fprintf(stderr, "%u CRCs, %llu cycles\n", next_crc, (unsigned long long)m.cycle);
	return next_crc > (uint32_t)frames ? 0 : 1;
}
