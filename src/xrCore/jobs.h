#pragma once
// Jobs with a priority and a way to cancel them, and small pieces of work that the main thread does under a budget
// per frame. Stands beside xr_task_group, which is unchanged. No engine headers here: tests/jobs builds it alone.
//
// Frame and Soon share one set of threads, Stream and Idle another one of lower priority, so streaming never takes a
// thread from the frame. In each set the lower of the two kinds leaves at least one thread free for the higher one.
//
// Every job must be waited for: a handle that goes away without jobs_wait is reported and then waited for, because
// the job may still use what its owner is about to destroy. A job must not throw.
#include <atomic>
#include <functional>
#include <memory>

#ifndef XRCORE_API
#define XRCORE_API
#endif

enum class JobPriority : unsigned char
{
	Frame, // needed in this frame
	Soon, // needed in the next frames
	Stream, // reading and unpacking the world
	Idle, // whenever nothing else is to do
};

// One token for a group of jobs. A job that runs for long asks cancelled() now and then. reset() starts a new group:
// the jobs of the old one stay cancelled. The token may be destroyed before its jobs, except by a job that reads it
class CancelToken
{
public:
	CancelToken() : flag(std::make_shared<std::atomic<bool>>(false)) {}
	CancelToken(const CancelToken&) = delete;
	CancelToken& operator=(const CancelToken&) = delete;
	bool cancelled() const { return flag->load(std::memory_order_acquire); }
	void reset() { flag = std::make_shared<std::atomic<bool>>(false); } // not while another thread uses the token

private:
	std::shared_ptr<std::atomic<bool>> flag;
	friend struct JobsAccess;
};

struct JobDesc
{
	JobPriority pri = JobPriority::Soon;
	CancelToken* cancel = nullptr;
	const char* name = "job"; // a literal, for the report of a job nobody waited for

	JobDesc() = default;
	JobDesc(JobPriority p, CancelToken* c = nullptr, const char* n = "job") : pri(p), cancel(c), name(n) {}
};

class XRCORE_API JobHandle
{
public:
	JobHandle() = default;
	JobHandle(JobHandle&& other) noexcept : job(std::move(other.job)) {}
	JobHandle& operator=(JobHandle&& other) noexcept;
	~JobHandle();
	explicit operator bool() const { return job != nullptr; }

private:
	std::shared_ptr<struct JobRecord> job;
	void drop();
	friend struct JobsAccess;
};

// After jobs_stop the job runs at once on the calling thread
[[nodiscard]] XRCORE_API JobHandle jobs_run(std::function<void()> fn, JobDesc desc = JobDesc());
// Returns when the job has ended or was cancelled before it began. A job that has not begun runs on the calling
// thread, so a job may wait for other jobs and no number of threads is too small
XRCORE_API void jobs_wait(JobHandle handle); // jobs_wait(std::move(h))
XRCORE_API bool jobs_done(const JobHandle& handle); // ended or cancelled; the handle still has to be waited for
// Jobs of the token that have not begun never run. Does not wait for those that run
XRCORE_API void jobs_cancel_group(CancelToken& token);

// fn runs on the main thread in one of the next frames, in the order of the calls. est_ms: what it may cost
XRCORE_API void main_apply(std::function<void()> fn, float est_ms);

// The rest is for the engine itself
struct MainApplyStats
{
	unsigned done = 0; // in this call
	unsigned left = 0;
	float ms = 0.f;
};
extern XRCORE_API float main_apply_budget_ms; // of one frame
// Once per frame on the main thread. Stops before a piece whose estimate no longer fits; the first one always runs,
// so that a piece larger than the budget is late but not stuck
XRCORE_API MainApplyStats main_apply_pump(float budget_ms);

// Optional: the threads otherwise start with the first job of their set. 0: chosen by the number of processors
XRCORE_API void jobs_start(unsigned frame_threads, unsigned stream_threads);
// Jobs that have not begun are cancelled, those that run are waited for, pieces for the main thread are dropped
XRCORE_API void jobs_stop();
XRCORE_API unsigned jobs_unwaited(); // jobs so far whose handle went away without jobs_wait
