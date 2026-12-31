// Jobs and pieces for the main thread (src/xrCore/jobs.cpp). Without an argument: all checks.
// "race": two jobs write one number without a lock, ThreadSanitizer must report it.
// "unwaited": a handle is dropped, the job system must report it and still wait; exit code 3 when it did.
#include "jobs.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

using ms = std::chrono::milliseconds;
static void nap(int n) { std::this_thread::sleep_for(ms(n)); }

// Waits without helping, so that only the threads of the pool can do the work
template <typename F>
static bool soon(F f, int limit = 10000)
{
	for (int i = 0; i < limit; ++i, nap(1))
		if (f())
			return true;
	return false;
}

static void every_job_once()
{
	for (JobPriority pri : {JobPriority::Frame, JobPriority::Soon, JobPriority::Stream, JobPriority::Idle})
	{
		std::vector<int> hits(3000, 0); // no atomics: the wait must publish them
		std::vector<JobHandle> handles;
		for (int& h : hits)
			handles.push_back(jobs_run([&h] { ++h; }, {pri}));
		for (JobHandle& h : handles)
			jobs_wait(std::move(h));
		for (int h : hits)
			CHECK(h == 1);
	}
	jobs_wait(JobHandle());
}

static int fib(int n)
{
	if (n < 2)
		return n;
	int a = 0;
	JobHandle h = jobs_run([&a, n] { a = fib(n - 1); }, {JobPriority::Frame});
	const int b = fib(n - 2);
	jobs_wait(std::move(h));
	return a + b;
}

// All threads for streaming are held; a Frame job still ends, without the help of a waiting thread
static void stream_never_holds_frame()
{
	std::atomic<bool> open{false};
	std::atomic<int> inside{0};
	std::vector<JobHandle> held;
	for (int i = 0; i < 12; ++i)
		held.push_back(jobs_run([&] { ++inside; while (!open) nap(1); }, {i & 1 ? JobPriority::Idle : JobPriority::Stream}));
	CHECK(soon([&] { return inside == 3; }));
	JobHandle frame = jobs_run([] {}, {JobPriority::Frame});
	JobHandle next = jobs_run([] {}, {JobPriority::Soon});
	CHECK(soon([&] { return jobs_done(frame) && jobs_done(next); }));
	CHECK(inside == 3);
	open = true;
	jobs_wait(std::move(frame));
	jobs_wait(std::move(next));
	for (JobHandle& h : held)
		jobs_wait(std::move(h));
}

// The low kind of a set leaves a thread to the high kind, and all of it runs in the end
static void low_leaves_a_thread(JobPriority high, JobPriority low, int threads)
{
	std::atomic<bool> open{false};
	std::atomic<int> inside{0};
	std::vector<JobHandle> held;
	for (int i = 0; i < 20; ++i)
		held.push_back(jobs_run([&] { ++inside; while (!open) nap(1); }, {low}));
	CHECK(soon([&] { return inside == threads - 1; }));
	nap(20);
	CHECK(inside == threads - 1);
	JobHandle h = jobs_run([] {}, {high});
	CHECK(soon([&] { return jobs_done(h); }));
	open = true;
	CHECK(soon([&] { return inside == 20; }));
	jobs_wait(std::move(h));
	for (JobHandle& x : held)
		jobs_wait(std::move(x));
}

static void cancel()
{
	std::atomic<bool> open{false};
	std::atomic<int> inside{0}, ran{0}, other{0};
	CancelToken group, stays;
	std::vector<JobHandle> held, queued, kept;
	for (int i = 0; i < 3; ++i)
		held.push_back(jobs_run([&] { ++inside; while (!open && !group.cancelled()) nap(1); }, {JobPriority::Stream, &group}));
	CHECK(soon([&] { return inside == 3; }));
	auto held_by_job = std::make_shared<int>(1);
	for (int i = 0; i < 100; ++i)
	{
		queued.push_back(jobs_run([&ran, held_by_job] { ++ran; }, {JobPriority::Stream, &group}));
		kept.push_back(jobs_run([&other] { ++other; }, {JobPriority::Stream, &stays}));
	}
	jobs_cancel_group(group);
	for (JobHandle& h : queued)
		CHECK(jobs_done(h));
	CHECK(held_by_job.use_count() == 1); // what a cancelled job held is released
	queued.push_back(jobs_run([&ran] { ++ran; }, {JobPriority::Stream, &group})); // comes too late
	for (auto* v : {&held, &queued, &kept})
		for (JobHandle& h : *v)
			jobs_wait(std::move(h));
	CHECK(ran == 0 && other == 100);
	group.reset();
	jobs_wait(jobs_run([&ran] { ++ran; }, {JobPriority::Stream, &group}));
	CHECK(ran == 1);
}

static void cancel_against_everything()
{
	for (int round = 0; round < 200; ++round)
	{
		CancelToken token;
		std::atomic<int> begun{0};
		std::vector<int> hits(64, 0);
		std::vector<JobHandle> handles;
		std::thread canceller([&] { while (begun < 5) std::this_thread::yield(); jobs_cancel_group(token); });
		begun = 5 * (round & 1);
		for (int i = 0; i < 64; ++i)
			handles.push_back(jobs_run([&, i] { ++hits[i]; ++begun; }, {JobPriority(i & 3), &token}));
		begun += 5;
		for (JobHandle& h : handles)
			jobs_wait(std::move(h));
		canceller.join();
		for (int h : hits)
			CHECK(h == 0 || h == 1);
	}
}

static void main_thread()
{
	std::vector<int> order; // only the main thread touches it
	const auto self = std::this_thread::get_id();
	for (int i = 0; i < 10; ++i)
		main_apply([&, i] { CHECK(std::this_thread::get_id() == self); nap(3); order.push_back(i); }, 3.f);
	MainApplyStats s = main_apply_pump(8.f);
	CHECK(s.done >= 1 && s.done <= 2 && s.left == 10 - s.done); // 3 + 3 fit, a third does not
	while (s.left)
		s = main_apply_pump(1.f);
	for (int i = 0; i < 10; ++i)
		CHECK(order[i] == i);
	// larger than the budget: alone in its frame, not stuck
	main_apply([&] { order.push_back(10); }, 50.f);
	main_apply([&] { order.push_back(11); }, 50.f);
	CHECK(main_apply_pump(1.f).done == 1);
	CHECK(main_apply_pump(1.f).done == 1);
	// an estimate that is too low: the clock counts
	for (int i = 0; i < 5; ++i)
		main_apply([] { nap(3); }, 0.f);
	s = main_apply_pump(2.f);
	CHECK(s.done == 1 && s.left == 4 && s.ms >= 2.9f);
	while (main_apply_pump(1000.f).left) {}
	// a piece that asks for the next one does not hold the frame for ever
	std::function<void()> again = [&] { main_apply(again, 0.1f); };
	again();
	CHECK(main_apply_pump(2.f).left == 1);
	again = [] {};
	while (main_apply_pump(2.f).left) {}
	// from many jobs
	std::vector<JobHandle> handles;
	int sum = 0;
	for (int i = 0; i < 2000; ++i)
		handles.push_back(jobs_run([&sum] { main_apply([&sum] { ++sum; }, 0.01f); }, {JobPriority(i & 3)}));
	while (sum < 1000)
		main_apply_pump(2.f);
	for (JobHandle& h : handles)
		jobs_wait(std::move(h));
	while (main_apply_pump(2.f).left) {}
	CHECK(sum == 2000);
}

static void many_threads_at_once()
{
	std::vector<std::thread> threads;
	std::atomic<int> sum{0};
	for (int t = 0; t < 6; ++t)
		threads.emplace_back([&sum, t] {
			for (int i = 0; i < 2000; ++i)
			{
				JobHandle a = jobs_run([&sum] { ++sum; }, {JobPriority((i + t) & 3)});
				JobHandle b = jobs_run([&sum] { ++sum; }, {JobPriority(i & 3)});
				if (i & 1)
					std::swap(a, b);
				jobs_wait(std::move(a));
				jobs_wait(std::move(b));
			}
		});
	for (std::thread& t : threads)
		t.join();
	CHECK(sum == 24000);
}

static void stop()
{
	std::atomic<int> ran{0};
	std::vector<JobHandle> handles;
	for (int i = 0; i < 300; ++i)
		handles.push_back(jobs_run([&ran] { nap(1); ++ran; }, {JobPriority(i & 3)}));
	main_apply([] { CHECK(false); }, 0.f);
	jobs_stop();
	const int before = ran;
	for (JobHandle& h : handles)
	{
		CHECK(jobs_done(h));
		jobs_wait(std::move(h));
	}
	CHECK(before == ran && ran < 300);
	jobs_wait(jobs_run([&ran] { ran = -1; })); // runs at once
	CHECK(ran == -1);
	CHECK(main_apply_pump(5.f).done == 0);
	jobs_stop();
}

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "race"))
	{
		int number = 0;
		std::atomic<int> inside{0};
		auto both = [&] { ++inside; while (inside < 2) std::this_thread::yield(); for (int i = 0; i < 1000; ++i) ++number; };
		JobHandle a = jobs_run(both, {JobPriority::Frame});
		JobHandle b = jobs_run(both, {JobPriority::Stream});
		jobs_wait(std::move(a));
		jobs_wait(std::move(b));
		printf("%d\n", number);
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "unwaited"))
	{
		std::atomic<bool> ended{false};
		{
			JobHandle h = jobs_run([&] { nap(20); ended = true; }, {JobPriority::Frame, nullptr, "planted"});
		}
		CHECK(ended);
		return jobs_unwaited() == 1 ? 3 : 1;
	}
	jobs_start(4, 3);
	every_job_once();
	CHECK(fib(16) == 987);
	stream_never_holds_frame();
	low_leaves_a_thread(JobPriority::Frame, JobPriority::Soon, 4);
	low_leaves_a_thread(JobPriority::Stream, JobPriority::Idle, 3);
	cancel();
	cancel_against_everything();
	main_thread();
	many_threads_at_once();
	stop();
	CHECK(jobs_unwaited() == 0);
	printf("jobs: all checks passed\n");
	return 0;
}
