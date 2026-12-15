// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cub_host_test.cpp - the CUB subset of the SDK, run on the host (Track
// #2433).  The headers' own kernels run over the thread emulator of
// cub_emu.h, and every result is compared with a reference written here with
// the standard library: sums and scans with loops over integers (exact), the
// sorts with std::stable_sort over the same ordered key.  It checks the
// block primitives (BlockScan, BlockLoad, BlockStore), DeviceReduce,
// DeviceScan (inclusive, exclusive, in place), DeviceRadixSort, the segmented
// radix sort and DeviceSegmentedSort, in both directions, over sizes that
// stop at and cross the tile edges, the size query, a too-small storage and
// a bit range.  Every check prints ok or FAIL; the exit status is the number
// of failures.

#define CUB_NATIVE_HOST_EMULATION 1
#include "cub_emu.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "check.h"

#include <cub/cub.cuh>

// xorshift: a small deterministic generator.
static uint32_t rng_state = 2463534242u;
static uint32_t next_random()
{
	uint32_t x = rng_state;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	rng_state = x;
	return x;
}

static char label[160];
#define NAME(...) (snprintf(label, sizeof label, __VA_ARGS__), label)

// ---- block primitives -----------------------------------------------------
enum { SCAN_THREADS = 96, TILE_THREADS = 64, TILE_ITEMS = 4 };

__global__ void k_block_scan(const int *in, int *out, int *total)
{
	typedef cub::BlockScan<int, SCAN_THREADS> Scan;
	__shared__ typename Scan::TempStorage temp;
	int inclusive, aggregate;

	Scan(temp).InclusiveSum(in[threadIdx.x], inclusive, aggregate);
	out[threadIdx.x] = inclusive;
	if (threadIdx.x == 0)
		*total = aggregate;
}

template <cub::BlockLoadAlgorithm LOAD, cub::BlockStoreAlgorithm STORE>
__global__ void k_tile_roundtrip(const int *in, int *seen, int *out)
{
	typedef cub::BlockLoad<int, TILE_THREADS, TILE_ITEMS, LOAD> Load;
	typedef cub::BlockStore<int, TILE_THREADS, TILE_ITEMS, STORE> Store;
	__shared__ union {
		typename Load::TempStorage load;
		typename Store::TempStorage store;
	} temp;
	int items[TILE_ITEMS];

	Load(temp.load).Load(in, items);
	for (int i = 0; i < TILE_ITEMS; i++)
		seen[threadIdx.x * TILE_ITEMS + i] = items[i];
	__syncthreads();
	Store(temp.store).Store(out, items);
}

static void test_block_primitives()
{
	int in[SCAN_THREADS], out[SCAN_THREADS], total = -1;
	bool scan_ok = true;
	int run = 0;

	for (int i = 0; i < SCAN_THREADS; i++)
		in[i] = (int)(next_random() % 100u) - 40;
	cub_native_emulate(k_block_scan, 1u, (unsigned)SCAN_THREADS, (const int *)in,
	    (int *)out, &total);
	for (int i = 0; i < SCAN_THREADS; i++) {
		run += in[i];
		scan_ok = scan_ok && out[i] == run;
	}
	truth("BlockScan: InclusiveSum is the prefix sum over a block of 96", scan_ok);
	truth("BlockScan: the aggregate is the sum of the block", total == run);

	int tile[TILE_THREADS * TILE_ITEMS], seen[TILE_THREADS * TILE_ITEMS];
	int back[TILE_THREADS * TILE_ITEMS];

	for (int i = 0; i < TILE_THREADS * TILE_ITEMS; i++)
		tile[i] = i * 7 + 1;
	memset(seen, 0, sizeof seen);
	memset(back, 0, sizeof back);
	cub_native_emulate(k_tile_roundtrip<cub::BLOCK_LOAD_DIRECT,
	    cub::BLOCK_STORE_DIRECT>, 1u, (unsigned)TILE_THREADS,
	    (const int *)tile, (int *)seen, (int *)back);
	truth("BlockLoad/BlockStore direct: thread t holds items 4t..4t+3",
	    memcmp(seen, tile, sizeof tile) == 0);
	truth("BlockLoad/BlockStore direct: the tile round-trips",
	    memcmp(back, tile, sizeof tile) == 0);
	memset(seen, 0, sizeof seen);
	memset(back, 0, sizeof back);
	cub_native_emulate(k_tile_roundtrip<cub::BLOCK_LOAD_WARP_TRANSPOSE,
	    cub::BLOCK_STORE_WARP_TRANSPOSE>, 1u, (unsigned)TILE_THREADS,
	    (const int *)tile, (int *)seen, (int *)back);
	truth("BlockLoad warp transpose: thread t holds items 4t..4t+3 (blocked)",
	    memcmp(seen, tile, sizeof tile) == 0);
	truth("BlockStore warp transpose: the tile round-trips",
	    memcmp(back, tile, sizeof tile) == 0);
}

// ---- DeviceReduce, DeviceScan ---------------------------------------------
static const size_t k_sizes[] = { 0, 1, 7, 255, 256, 257, 2047, 2048, 2049,
    4096, 5000, 70000 };

static void test_reduce_scan()
{
	for (size_t n : k_sizes) {
		std::vector<int> in(n), out(n + 1), want(n);
		int sum = 0, got = -1, *d_out = &got;
		size_t bytes = 0;
		bool inc_ok = true, exc_ok = true, inplace_ok = true;

		for (size_t i = 0; i < n; i++)
			in[i] = (int)(next_random() % 21u) - 10;
		for (size_t i = 0; i < n; i++)
			sum += in[i];
		cub::DeviceReduce::Sum(NULL, bytes, in.data(), d_out, n, (cudaStream_t)0);
		std::vector<char> temp(bytes);
		truth(NAME("DeviceReduce::Sum n=%zu: a size query answers a nonzero size", n),
		    bytes > 0);
		cub::DeviceReduce::Sum(temp.data(), bytes, in.data(), d_out, n,
		    (cudaStream_t)0);
		truth(NAME("DeviceReduce::Sum n=%zu: the sum is exact", n), got == sum);

		size_t sbytes = 0;
		cub::DeviceScan::InclusiveSum(NULL, sbytes, in.data(), out.data(), n,
		    (cudaStream_t)0);
		std::vector<char> stemp(sbytes);
		cub::DeviceScan::InclusiveSum(stemp.data(), sbytes, in.data(), out.data(),
		    n, (cudaStream_t)0);
		int run = 0;
		for (size_t i = 0; i < n; i++) {
			run += in[i];
			inc_ok = inc_ok && out[i] == run;
		}
		truth(NAME("DeviceScan::InclusiveSum n=%zu is the prefix sum", n), inc_ok);
		cub::DeviceScan::ExclusiveSum(stemp.data(), sbytes, in.data(), out.data(),
		    n, (cudaStream_t)0);
		run = 0;
		for (size_t i = 0; i < n; i++) {
			exc_ok = exc_ok && out[i] == run;
			run += in[i];
		}
		truth(NAME("DeviceScan::ExclusiveSum n=%zu is the prefix sum before each item", n),
		    exc_ok);
		want = in;
		cub::DeviceScan::InclusiveSum(stemp.data(), sbytes, want.data(), want.data(),
		    n, (cudaStream_t)0);
		run = 0;
		for (size_t i = 0; i < n; i++) {
			run += in[i];
			inplace_ok = inplace_ok && want[i] == run;
		}
		truth(NAME("DeviceScan::InclusiveSum n=%zu works in place", n), inplace_ok);
	}
	{
		std::vector<int> in(5000, 1);
		int got = 0;
		size_t bytes = 0;

		cub::DeviceReduce::Sum(NULL, bytes, in.data(), &got, in.size(),
		    (cudaStream_t)0);
		std::vector<char> small(bytes);
		bytes = 0;
		truth("DeviceReduce::Sum refuses a storage too small",
		    cub::DeviceReduce::Sum(small.data(), bytes, in.data(), &got,
		    in.size(), (cudaStream_t)0) == cudaErrorInvalidValue);
	}
	{
		std::vector<float> in(3000), out(3000);
		bool ok = true;
		size_t bytes = 0;
		float run = 0.0f;

		for (size_t i = 0; i < in.size(); i++)
			in[i] = (float)(next_random() % 8u);
		cub::DeviceScan::InclusiveSum(NULL, bytes, in.data(), out.data(), in.size(),
		    (cudaStream_t)0);
		std::vector<char> temp(bytes);
		cub::DeviceScan::InclusiveSum(temp.data(), bytes, in.data(), out.data(),
		    in.size(), (cudaStream_t)0);
		for (size_t i = 0; i < in.size(); i++) {
			run += in[i];
			ok = ok && out[i] == run;
		}
		truth("DeviceScan::InclusiveSum on float (small integers) is exact", ok);
	}
}

// ---- the sorts ------------------------------------------------------------
// ordered_ref: the integer whose order is the order of the key, written here
// from the definition and not from the header: an unsigned key is itself, a
// signed one has its sign bit flipped, a float has every bit flipped when it
// is negative and only its sign bit when it is not.
template <class K> static uint64_t ordered_ref(K key)
{
	const int width = (int)sizeof(K) * 8;
	const uint64_t sign = (uint64_t)1 << (width - 1);
	const uint64_t all = width == 64 ? ~(uint64_t)0 : (((uint64_t)1 << width) - 1);
	uint64_t u = 0;

	memcpy(&u, &key, sizeof(K));
	if (std::is_floating_point<K>::value)
		return (u & sign) != 0 ? (~u & all) : (u | sign);
	if (std::is_signed<K>::value)
		return u ^ sign;
	return u;
}

// ref_order: the indices lo..hi-1 ordered by the bits [begin_bit, end_bit) of
// the ordered key, stably, ascending or descending.
template <class K>
static std::vector<int> ref_order(const K *keys, size_t lo, size_t hi,
    int begin_bit, int end_bit, bool descending)
{
	const int key_bits = (int)sizeof(K) * 8;
	const int last = end_bit < key_bits ? end_bit : key_bits;
	const int width = last - begin_bit;
	const uint64_t mask = width <= 0 ? 0 : (width >= 64 ? ~(uint64_t)0 :
	    (((uint64_t)1 << width) - 1));
	std::vector<int> idx;

	for (size_t i = lo; i < hi; i++)
		idx.push_back((int)i);
	std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
		const uint64_t ka = (ordered_ref(keys[a]) >> begin_bit) & mask;
		const uint64_t kb = (ordered_ref(keys[b]) >> begin_bit) & mask;

		return descending ? ka > kb : ka < kb;
	});
	return idx;
}

template <class K> static K make_key(uint32_t r);
template <> float make_key<float>(uint32_t r)
{
	switch (r % 11u) {
	case 0: return 0.0f;
	case 1: return -0.0f;
	case 2: return INFINITY;
	case 3: return -INFINITY;
	case 4: return (float)(int)(r >> 8) / 1000.0f;	// repeats
	case 5: return float_of_bits(0x7FC00001u);	// a positive NaN
	case 6: return float_of_bits(0xFFC00000u);	// a negative NaN
	default: return float_of_bits(r * 2654435761u) ;
	}
}
template <> int32_t make_key<int32_t>(uint32_t r) { return (int32_t)r; }
template <> uint64_t make_key<uint64_t>(uint32_t r)
{
	return ((uint64_t)r << 32) | (r % 5u);
}
template <> uint32_t make_key<uint32_t>(uint32_t r) { return r % 300u; }

template <class K>
static void test_sort(const char *type, size_t n, int begin_bit, int end_bit,
    bool descending)
{
	std::vector<K> keys(n), out_keys(n, K());
	std::vector<int> vals(n), out_vals(n, -1);
	size_t bytes = 0;
	bool ok = true;

	for (size_t i = 0; i < n; i++) {
		K k = make_key<K>(next_random());

		keys[i] = k;
		vals[i] = (int)i;
	}
	auto call = [&](void *temp) {
		return descending ?
		    cub::DeviceRadixSort::SortPairsDescending(temp, bytes,
		    keys.data(), out_keys.data(), vals.data(), out_vals.data(), n,
		    begin_bit, end_bit, (cudaStream_t)0) :
		    cub::DeviceRadixSort::SortPairs(temp, bytes, keys.data(),
		    out_keys.data(), vals.data(), out_vals.data(), n, begin_bit,
		    end_bit, (cudaStream_t)0);
	};
	call(NULL);
	std::vector<char> temp(bytes);
	call(temp.data());
	const std::vector<int> want = ref_order(keys.data(), 0, n, begin_bit,
	    end_bit, descending);
	for (size_t i = 0; i < n; i++)
		ok = ok && out_vals[i] == want[i] &&
		    memcmp(&out_keys[i], &keys[want[i]], sizeof(K)) == 0;
	truth(NAME("SortPairs%s %s n=%zu bits %d..%d matches a stable sort",
	    descending ? "Descending" : "", type, n, begin_bit, end_bit), ok);
}

template <class K>
static void test_segmented(const char *type, bool radix, bool descending)
{
	const size_t n = 6000;
	const int segments = 9;
	// Segments: empty, small, one tile, more than a tile, and a gap that no
	// segment covers (items 5000..5499 are in no segment).
	const int begins[segments] = { 0, 0, 3, 100, 1124, 2500, 2500, 4000, 5500 };
	const int ends[segments] = { 0, 3, 100, 1124, 2500, 2500, 4000, 5000, 6000 };
	std::vector<K> keys(n), out_keys(n, make_key<K>(12345u));
	std::vector<int> vals(n), out_vals(n, -7);
	const std::vector<K> sentinel_keys = out_keys;
	size_t bytes = 0;
	bool ok = true, untouched = true;

	for (size_t i = 0; i < n; i++) {
		K k = make_key<K>(next_random());

		keys[i] = k;
		vals[i] = (int)i;
	}
	const int bits = (int)sizeof(K) * 8;
	auto call = [&](void *temp) {
		if (radix)
			return descending ?
			    cub::DeviceSegmentedRadixSort::SortPairsDescending(temp,
			    bytes, keys.data(), out_keys.data(), vals.data(),
			    out_vals.data(), n, segments, begins, ends, 0, bits,
			    (cudaStream_t)0) :
			    cub::DeviceSegmentedRadixSort::SortPairs(temp, bytes,
			    keys.data(), out_keys.data(), vals.data(), out_vals.data(),
			    n, segments, begins, ends, 0, bits, (cudaStream_t)0);
		return descending ?
		    cub::DeviceSegmentedSort::SortPairsDescending(temp, bytes,
		    keys.data(), out_keys.data(), vals.data(), out_vals.data(), n,
		    segments, begins, ends, (cudaStream_t)0) :
		    cub::DeviceSegmentedSort::SortPairs(temp, bytes, keys.data(),
		    out_keys.data(), vals.data(), out_vals.data(), n, segments,
		    begins, ends, (cudaStream_t)0);
	};
	call(NULL);
	std::vector<char> temp(bytes);
	call(temp.data());
	std::vector<bool> covered(n, false);
	for (int s = 0; s < segments; s++) {
		const std::vector<int> want = ref_order(keys.data(), begins[s],
		    ends[s], 0, bits, descending);

		for (int i = begins[s]; i < ends[s]; i++) {
			covered[i] = true;
			ok = ok && out_vals[i] == want[i - begins[s]] &&
			    memcmp(&out_keys[i], &keys[want[i - begins[s]]], sizeof(K)) == 0;
		}
	}
	for (size_t i = 0; i < n; i++)
		if (!covered[i])
			untouched = untouched && out_vals[i] == -7 &&
			    memcmp(&out_keys[i], &sentinel_keys[i], sizeof(K)) == 0;
	truth(NAME("%s %s%s: every segment is a stable sort", radix ?
	    "DeviceSegmentedRadixSort::SortPairs" : "DeviceSegmentedSort::SortPairs",
	    type, descending ? " descending" : ""), ok);
	truth(NAME("%s %s%s: items outside every segment are not written", radix ?
	    "DeviceSegmentedRadixSort::SortPairs" : "DeviceSegmentedSort::SortPairs",
	    type, descending ? " descending" : ""), untouched);
}

static void test_sorts()
{
	static const size_t sizes[] = { 0, 1, 2, 100, 1023, 1024, 1025, 5000 };

	for (size_t n : sizes)
		for (int d = 0; d < 2; d++) {
			test_sort<float>("float", n, 0, 32, d != 0);
			test_sort<int32_t>("int32", n, 0, 32, d != 0);
		}
	test_sort<uint64_t>("uint64", 3000, 0, 64, false);
	test_sort<uint64_t>("uint64", 3000, 0, 64, true);
	test_sort<uint32_t>("uint32", 3000, 0, 32, false);
	test_sort<uint32_t>("uint32", 3000, 4, 11, false);	// a bit range of two odd digits
	test_sort<uint32_t>("uint32", 3000, 8, 8, false);	// no bits: a stable copy
	test_sort<uint32_t>("uint32", 3000, 0, 4, true);	// one digit
	for (int radix = 0; radix < 2; radix++)
		for (int d = 0; d < 2; d++) {
			test_segmented<float>("float", radix != 0, d != 0);
			test_segmented<int32_t>("int32", radix != 0, d != 0);
		}
	{
		// A too-small storage is refused.
		std::vector<float> k(2000, 1.0f), ko(2000);
		std::vector<int> v(2000, 1), vo(2000);
		size_t bytes = 0;

		cub::DeviceRadixSort::SortPairs(NULL, bytes, k.data(), ko.data(), v.data(),
		    vo.data(), k.size());
		std::vector<char> small(bytes);
		bytes = 1;
		truth("DeviceRadixSort::SortPairs refuses a storage too small",
		    cub::DeviceRadixSort::SortPairs(small.data(), bytes, k.data(),
		    ko.data(), v.data(), vo.data(), k.size()) == cudaErrorInvalidValue);
	}
}

// A fixed order of floats, written by hand: it does not come from the header.
static void test_float_order_by_value()
{
	const float want[] = { float_of_bits(0xFFC00000u), -INFINITY, -2.0f, -1.0f,
	    -0.0f, 0.0f, 1.0f, 2.0f, INFINITY, float_of_bits(0x7FC00001u) };
	const int n = (int)(sizeof want / sizeof want[0]);
	float in[10], out[10];
	int vals[10], vout[10];
	size_t bytes = 0;
	bool ok = true;

	for (int i = 0; i < n; i++) {
		in[i] = want[(i * 7) % n];
		vals[i] = i;
	}
	cub::DeviceRadixSort::SortPairs(NULL, bytes, in, out, vals, vout, n);
	std::vector<char> temp(bytes);
	cub::DeviceRadixSort::SortPairs(temp.data(), bytes, in, out, vals, vout, n);
	for (int i = 0; i < n; i++)
		ok = ok && memcmp(&out[i], &want[i], sizeof(float)) == 0;
	truth("SortPairs orders floats: negative NaN, -inf, -2, -1, -0, +0, 1, 2, +inf, positive NaN", ok);
}

// Refusals: a negative count, a bad bit range, a storage too small.
static void test_refusals()
{
	std::vector<float> k(100, 1.0f), ko(100);
	std::vector<int> v(100, 1), vo(100);
	int sum = 0;
	size_t bytes = 0;
	const int off[2] = { 0, 100 };

	cub::DeviceRadixSort::SortPairs(NULL, bytes, k.data(), ko.data(), v.data(),
	    vo.data(), 100);
	std::vector<char> temp(bytes);
	truth("SortPairs refuses a negative count", cub::DeviceRadixSort::SortPairs(
	    temp.data(), bytes, k.data(), ko.data(), v.data(), vo.data(), -1) ==
	    cudaErrorInvalidValue);
	truth("SortPairs refuses a negative begin_bit", cub::DeviceRadixSort::SortPairs(
	    temp.data(), bytes, k.data(), ko.data(), v.data(), vo.data(), 100, -1, 32) ==
	    cudaErrorInvalidValue);
	truth("SortPairs refuses end_bit below begin_bit", cub::DeviceRadixSort::SortPairs(
	    temp.data(), bytes, k.data(), ko.data(), v.data(), vo.data(), 100, 8, 4) ==
	    cudaErrorInvalidValue);
	truth("SegmentedRadixSort refuses a negative segment count",
	    cub::DeviceSegmentedRadixSort::SortPairs(temp.data(), bytes, k.data(),
	    ko.data(), v.data(), vo.data(), 100, -1, off, off + 1, 0, 32) ==
	    cudaErrorInvalidValue);
	truth("DeviceReduce::Sum refuses a negative count", cub::DeviceReduce::Sum(
	    temp.data(), bytes, v.data(), &sum, -5) == cudaErrorInvalidValue);
	truth("DeviceScan::InclusiveSum refuses a negative count",
	    cub::DeviceScan::InclusiveSum(temp.data(), bytes, v.data(), vo.data(), -5) ==
	    cudaErrorInvalidValue);
	size_t small = 1;
	truth("a storage too small is refused", cub::DeviceRadixSort::SortPairs(
	    temp.data(), small, k.data(), ko.data(), v.data(), vo.data(), 100) ==
	    cudaErrorInvalidValue);
	truth("a storage too small is answered with the size needed", small == bytes);
	// The begin and end offsets may be of different types.
	const int begins[1] = { 0 };
	int ends[1] = { 100 };
	size_t seg_bytes = 0;
	cub::DeviceSegmentedSort::SortPairs(NULL, seg_bytes, k.data(), ko.data(),
	    v.data(), vo.data(), 100, 1, begins, ends);
	truth("the segmented sorts take begin and end iterators of different types",
	    seg_bytes > 0);
}

int main(void)
{
	test_block_primitives();
	test_reduce_scan();
	test_sorts();
	test_float_order_by_value();
	test_refusals();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}
