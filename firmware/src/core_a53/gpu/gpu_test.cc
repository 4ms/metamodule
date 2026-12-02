// prox's GPU bring-up test: stm32mp2-baremetal's gpu/main.cc tests (RS fill, blit, ring throughput, compute, image
// blend, 3D), on the i.MX8MN's GC7000UL, plus one on the display: the GPU fills bands of the framebuffer, outside the
// GUI's area, so they stay on the screen. Built with PROX_GPU_TEST (cmake/imx8m.cmake), run by core 1 before the GUI.

#include "gpu_test.hh"
#include "gpu.hh"
#include "etna.hh"
#include "etna_3d_tests.hh"
#include "etna_port.hh"
#include <cstdint>

namespace
{
constexpr uint32_t ImgWidth = 1024;
constexpr uint32_t ImgHeight = 1024;
constexpr uint32_t ClearColor = 0x4D5A11AC;

// Swap the red and blue channels of an A8R8G8B8 pixel: 0xAARRGGBB -> 0xAABBGGRR
constexpr uint32_t swap_rb(uint32_t px)
{
	return (px & 0xFF00FF00u) | ((px >> 16) & 0xFFu) | ((px & 0xFFu) << 16);
}

// Exercise the WAIT/LINK ring: run N small clears two ways and compare.
//  - sequential: submit + wait for each (one op in flight at a time)
//  - pipelined:  submit all N, then wait only for the last
// The FE is never reset between ops (it has been running the ring since
// init()); pipelining lets it run them back-to-back with no host round-trip.
bool test_throughput(etna::Gpu &gpu)
{
	constexpr int N = 16;	   // <= 29 so the rolling event ids stay distinct
	constexpr uint32_t W = 64; // small: per-op overhead, not RS bandwidth, dominates
	constexpr uint32_t H = 64;

	auto buf = gpu.alloc(W * H * 4);
	if (!buf)
		return false;

	auto t0 = read_cntpct();
	for (int i = 0; i < N; i++) {
		auto cs = gpu.new_cmd_stream();
		etna::clear(cs, buf, W, H, 0x11223300u | i);
		if (!gpu.submit_and_wait(cs))
			return false;
	}
	auto seq = (uint32_t)(read_cntpct() - t0);

	auto t1 = read_cntpct();
	etna::Fence last;
	for (int i = 0; i < N; i++) {
		auto cs = gpu.new_cmd_stream();
		etna::clear(cs, buf, W, H, 0x22334400u | i);
		last = gpu.submit(cs); // queue without waiting
	}
	if (!gpu.wait(last)) // one wait for the whole batch (FIFO -> last is last)
		return false;
	auto pipe = (uint32_t)(read_cntpct() - t1);

	print("Ring throughput (", int(N), " x ", int(W), "x", int(H), " clears): ");
	print("sequential ", seq, " ticks, pipelined ", pipe, " ticks\n");
	return true;
}

// Fill a buffer with a solid color via the RS engine, and verify with the CPU.
bool test_fill(etna::Gpu &gpu, const etna::Bo &fb)
{
	auto pixels = fb.span<uint32_t>();
	for (uint32_t i = 0; i < ImgWidth * ImgHeight; i++)
		pixels[i] = 0xDEADBEEF; // poison so a partial fill is obvious
	fb.cpu_fini(etna::RelocWrite);

	auto cs = gpu.new_cmd_stream();
	etna::clear(cs, fb, ImgWidth, ImgHeight, ClearColor);

	auto start = read_cntpct();
	if (!gpu.submit_and_wait(cs))
		return false;
	auto end = read_cntpct();
	uint32_t mbps = (start != end) ? static_cast<uint32_t>(ImgWidth * ImgHeight * 4 * (read_cntfreq() / 1'000'000) / (end - start)) : 0;
	print("RS fill (", ImgWidth, "x", ImgHeight, ") in ", (end - start), " ticks (", mbps, " MB/s)");

	// Uncomment to print ddr report:
	// perfmon::ddr_report("RS fill", ddr, (uint64_t)ImgWidth * ImgHeight * 4);

	fb.cpu_prep(etna::RelocRead);
	for (uint32_t i = 0; i < ImgWidth * ImgHeight; i++) {
		if (pixels[i] != ClearColor) {
			print("\nERROR: fill wrong at [", i, "] = 0x", Hex{pixels[i]}, "\n");
			return false;
		}
	}
	print("   -- verified. \\o/\n");
	return true;
}

// A/B control for the GPU RS fill: fill the SAME 4 MB cacheable buffer from the
// A35 (memset + dcache clean, so the writes actually reach DDR), measured by the
// same DDRPERFM probe. The CPU streams sequential 64-byte cache-line writebacks
// -- ideal DRAM row locality. Comparing writes/activate against the GPU fill
// tells us whether the GPU's row-thrashing is the GPU's write stream or the DDR
// controller's page policy (which would hit the CPU equally).
bool test_cpu_fill(const etna::Bo &fb)
{
	auto pixels = fb.span<uint32_t>();
	fb.cpu_prep(etna::RelocRead); // start cold: invalidate so the fill really evicts to DDR

	auto start = read_cntpct();
	for (uint32_t i = 0; i < ImgWidth * ImgHeight; i++)
		pixels[i] = ClearColor;
	fb.cpu_fini(etna::RelocWrite); // clean dcache -> push the whole 4 MB out to DDR
	auto end = read_cntpct();

	uint32_t mbps = (start != end) ? static_cast<uint32_t>(ImgWidth * ImgHeight * 4 * (read_cntfreq() / 1'000'000) / (end - start)) : 0;
	print("  vs. CPU fill (", ImgWidth, "x", ImgHeight, ") in ", (end - start), " ticks (", mbps, " MB/s)\n");

	// Uncomment to print ddr report:
	// perfmon::ddr_report("CPU fill", ddr, (uint64_t)ImgWidth * ImgHeight * 4);

	return true;
}

// Copy source -> dest through the RS engine, swapping R and B in flight, and
// verify the per-pixel transform with the CPU.
bool test_blit_convert(etna::Gpu &gpu, const etna::Bo &dst, const etna::Bo &src)
{
	auto s = src.span<uint32_t>();
	auto d = dst.span<uint32_t>();
	for (uint32_t y = 0; y < ImgHeight; y++)
		for (uint32_t x = 0; x < ImgWidth; x++)
			s[y * ImgWidth + x] = 0xFF000000u | ((x & 0xFFu) << 16) | ((y & 0xFFu) << 8) | ((x + y) & 0xFFu);
	for (uint32_t i = 0; i < ImgWidth * ImgHeight; i++)
		d[i] = 0xDEADBEEF;
	src.cpu_fini(etna::RelocWrite);
	dst.cpu_fini(etna::RelocWrite);

	auto cs = gpu.new_cmd_stream();
	etna::blit(cs, dst, src, ImgWidth, ImgHeight, etna::Format::A8R8G8B8, etna::BlitSwapRB);

	auto start = read_cntpct();
	if (!gpu.submit_and_wait(cs))
		return false;
	auto end = read_cntpct();
	print("RS blit+convert (", ImgWidth, "x", ImgHeight, ") in ", (end - start), " ticks\n");

	dst.cpu_prep(etna::RelocRead);
	for (uint32_t i = 0; i < ImgWidth * ImgHeight; i++) {
		if (d[i] != swap_rb(s[i])) {
			print("ERROR: blit wrong at [", int(i), "] src 0x", Hex{s[i]});
			print(" expected 0x", Hex{swap_rb(s[i])}, " got 0x", Hex{d[i]}, "\n");
			return false;
		}
	}
	print("GPU copied ", int(ImgWidth), "x", int(ImgHeight), ", swapping R<->B -- verified. \\o/\n");
	return true;
}

// Real-image integration: alpha-blend two ARGB8888 images with a per-pixel
// alpha, on the programmable shader cores via the compute API. An ARGB W x H
// image is just a u8 image of (4*W) x H, so the per-byte alpha-lerp kernel
// blends each color channel independently:
//     out = mul_hi(A, alpha) + mul_hi(B, 255-alpha)   (per byte)
// A = red horizontal gradient, B = blue vertical gradient, alpha = a left->right
// ramp (same across a pixel's 4 bytes), so the result cross-fades A into B.
bool test_image_blend(etna::Gpu &gpu)
{
	constexpr uint32_t W = 512, H = 512; // ARGB pixels
	constexpr uint32_t BW = W * 4;		 // width in BYTES (the u8 image width; 2048 % 16 == 0)

	auto a = gpu.alloc(BW * H);
	auto b = gpu.alloc(BW * H);
	auto alpha = gpu.alloc(BW * H);
	auto out = gpu.alloc(BW * H);
	if (!a || !b || !alpha || !out)
		return false;

	auto ap = a.span<uint8_t>();
	auto bp = b.span<uint8_t>();
	auto lp = alpha.span<uint8_t>();
	for (uint32_t y = 0; y < H; y++)
		for (uint32_t x = 0; x < W; x++) {
			uint32_t p = (y * W + x) * 4;			   // byte offset of pixel (B,G,R,A)
			uint8_t av = uint8_t((x * 255) / (W - 1)); // alpha ramps left -> right
			ap[p + 0] = 0;
			ap[p + 1] = 0;
			ap[p + 2] = uint8_t((x * 255) / (W - 1)); // A: red gradient
			ap[p + 3] = 255;
			bp[p + 0] = uint8_t((y * 255) / (H - 1)); // B: blue gradient
			bp[p + 1] = 0;
			bp[p + 2] = 0;
			bp[p + 3] = 255;
			lp[p + 0] = lp[p + 1] = lp[p + 2] = lp[p + 3] = av; // same alpha per channel
		}
	a.cpu_fini(etna::RelocWrite);
	b.cpu_fini(etna::RelocWrite);
	alpha.cpu_fini(etna::RelocWrite);

	auto blend = etna::make_kernel(gpu, ppu::build_blend_lerp_shader);
	if (!blend)
		return false;

	auto start = read_cntpct();
	if (!etna::compute(gpu, blend, out, a, b, alpha, BW, H))
		return false;
	auto gpu_ticks = read_cntpct() - start;
	print("Alpha-blended two ", W, "x", H, " ARGB images (GPU) in ", gpu_ticks, " ticks\n");

	out.cpu_prep(etna::RelocRead);
	auto op = out.span<uint8_t>();
	for (uint32_t i = 0; i < BW * H; i++) {
		uint32_t al = lp[i];
		uint8_t expect = uint8_t(((uint32_t(ap[i]) * al) >> 8) + ((uint32_t(bp[i]) * (255 - al)) >> 8));
		if (op[i] != expect) {
			print("ERROR: image blend wrong at byte ", int(i), " got ", int(op[i]), " expected ", int(expect), "\n");
			return false;
		}
	}
	print("GPU alpha-blended ", W, "x", H, " ARGB (per-channel lerp) -- verified. \\o/\n");

	// Pure-CPU reference: the identical per-byte math on the identical buffers,
	// timed the same way, so the GPU compute path can be compared head to head.
	auto ocpu = gpu.alloc(BW * H);
	if (!ocpu)
		return false;
	auto cp = ocpu.span<uint8_t>();
	auto cstart = read_cntpct();
	for (uint32_t i = 0; i < BW * H; i++) {
		uint32_t al = lp[i];
		cp[i] = uint8_t(((uint32_t(ap[i]) * al) >> 8) + ((uint32_t(bp[i]) * (255 - al)) >> 8));
	}
	auto cpu_ticks = read_cntpct() - cstart;
	print("Same blend on the CPU in ", cpu_ticks, " ticks");
	if (cpu_ticks) {
		int ratio = (cpu_ticks * 10 + 5) / gpu_ticks;
		int i_ratio = ratio / 10;
		int f_ratio = ratio - i_ratio * 10;
		print(" (CPU / GPU = ", i_ratio, ".", f_ratio, "x)");
	}
	print("\n");

	// The CPU result must match the GPU's, byte for byte.
	for (uint32_t i = 0; i < BW * H; i++)
		if (cp[i] != op[i]) {
			print("ERROR: CPU/GPU blend mismatch at byte ", int(i), "\n");
			return false;
		}

	return true;
}


// The GPU draws into the framebuffer the display scans out: a solid band above the GUI (RS clear), and a gradient
// band below it (RS blit from a buffer the CPU drew, swapping R and B). The framebuffer is cacheable on the A53s:
// invalidate it after the GPU writes, so the CPU's (clean) lines don't hide them.
bool test_display(etna::Gpu &gpu, uint32_t *fb, uint32_t width, uint32_t height, uint32_t band_height)
{
	auto band_bytes = width * band_height * 4;
	etna::Bo top{.phys = uint32_t(reinterpret_cast<uintptr_t>(fb)), .bytes = band_bytes};
	etna::Bo bottom{.phys = uint32_t(reinterpret_cast<uintptr_t>(fb + (height - band_height) * width)),
					.bytes = band_bytes};

	auto cs = gpu.new_cmd_stream();
	etna::clear(cs, top, width, band_height, 0xFF1060C0);
	if (!gpu.submit_and_wait(cs))
		return false;
	top.cpu_prep(etna::RelocRead);

	auto src = gpu.alloc(band_bytes);
	if (!src)
		return false;
	auto s = src.span<uint32_t>();
	for (uint32_t y = 0; y < band_height; y++)
		for (uint32_t x = 0; x < width; x++)
			s[y * width + x] = 0xFF000000u | (((x * 255) / width) << 16) | (((y * 255) / band_height) << 8) | 0x40;
	src.cpu_fini(etna::RelocWrite);

	auto cs2 = gpu.new_cmd_stream();
	etna::blit(cs2, bottom, src, width, band_height, etna::Format::A8R8G8B8, etna::BlitSwapRB);
	if (!gpu.submit_and_wait(cs2))
		return false;
	bottom.cpu_prep(etna::RelocRead);

	auto t = top.span<uint32_t>();
	auto b = bottom.span<uint32_t>();
	bool ok = t[0] == 0xFF1060C0 && t[t.size() - 1] == 0xFF1060C0 && b[width + 5] == swap_rb(s[width + 5]);
	print("GPU drew on the display: a blue band at the top, a gradient band at the bottom",
		  ok ? " -- verified. \\o/\n" : " -- WRONG\n");
	return ok;
}

// Compute on this core: the copy kernel's EVIS store byte range is (16 / cores) - 1. Build it for 1, 2 and 4
// "cores" (store ranges 16, 8, 4 bytes) and show what each writes: the first 32 bytes of a 64x6 u8 copy
// (in[i] = i, out poisoned with 0xEE).
void compute_probe(etna::Gpu &gpu)
{
	constexpr uint32_t W = 64, H = 6, N = W * H;
	auto in = gpu.alloc(N);
	if (!in)
		return;
	auto ib = in.span<uint8_t>();
	for (uint32_t i = 0; i < N; i++)
		ib[i] = uint8_t(i);
	in.cpu_fini(etna::RelocWrite);

	for (uint32_t cores : {1u, 2u, 4u}) {
		uint32_t inst[32];
		auto si = ppu::build_copy_shader(inst, 0x7, cores);
		etna::Kernel k;
		k.binary = gpu.alloc(si.inst_dwords * 4);
		auto out = gpu.alloc(N);
		if (!k.binary || !out)
			return;
		auto kp = k.binary.span<uint32_t>();
		for (unsigned i = 0; i < si.inst_dwords; i++)
			kp[i] = inst[i];
		k.binary.cpu_fini(etna::RelocWrite);
		k.inst_dwords = si.inst_dwords;
		k.reg_count = si.reg_count;

		auto ob = out.span<uint8_t>();
		for (auto &b : ob)
			b = 0xEE;
		out.cpu_fini(etna::RelocWrite);

		bool ran = etna::compute(gpu, k, out, in, W, H);
		out.cpu_prep(etna::RelocRead);
		uint32_t written = 0;
		for (auto b : ob)
			written += b != 0xEE;
		print("copy, store range ", int(16 / cores), " bytes: ", ran ? "ran" : "FAILED", ", ", int(written), " of ",
			  int(N), " bytes written:");
		for (unsigned i = 0; i < 32; i++)
			print(" ", int(ob[i]));
		print("\n");
	}
}

} // namespace

namespace MetaModule
{

bool run_gpu_tests(uint32_t *framebuffer, uint32_t width, uint32_t height, uint32_t band_height)
{
	print("\nGPU tests (etna, on the GC7000UL)\n");

	bool ok = init_gpu();
	if (!ok) {
		print("\nGPU tests: FAILED (bring-up)\n");
		return false;
	}
	auto &gpu = *MetaModule::gpu();

	if (ok)
		ok = test_display(gpu, framebuffer, width, height, band_height);

	etna::Bo fb, src;
	if (ok) {
		fb = gpu.alloc(ImgWidth * ImgHeight * 4);
		src = gpu.alloc(ImgWidth * ImgHeight * 4);
		ok = fb && src;
		if (!ok)
			print("ERROR: could not allocate GPU buffers\n");
	}

	if (!ok) {
		print("\nGPU tests: FAILED (bring-up)\n");
		return false;
	}

	// Each section runs even if one before it failed
	bool all_ok = true;
	auto run = [&](const char *name, bool result) {
		print("  [", name, result ? ": ok]\n" : ": FAILED]\n");
		all_ok &= result;
	};

	print("\nRS Engine tests:\n");
	run("fill", test_fill(gpu, fb));
	run("cpu fill", test_cpu_fill(fb));
	run("blit+convert", test_blit_convert(gpu, fb, src));
	run("throughput", test_throughput(gpu));

	print("\nPPU compute/shader tests:\n");
	compute_probe(gpu);
	run("compute suite", etna::compute_test(gpu));
	run("image blend", test_image_blend(gpu));

	print("\n3D tests:\n");
	run("triangle", triangle_test(gpu));
	run("triangle color", triangle_color_test(gpu));
	run("triangle depth", triangle_depth_test(gpu));
	run("triangle texture", triangle_texture_test(gpu));
	run("spinning cube", spinning_cube_test(gpu));

	ok = all_ok;
	print(ok ? "\nGPU tests: SUCCESS\n" : "\nGPU tests: FAILED (see above)\n");
	return ok;
}

} // namespace MetaModule
