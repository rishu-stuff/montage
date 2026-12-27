#include "ProjectWriter.h"

#include <QPointer>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <utility>
#include <vector>

namespace montage {

namespace {
std::atomic<int> overdue{kSaveOverdueMs};
}

int ProjectWriter::overdueMs() { return overdue; }
void ProjectWriter::setOverdueMs(int ms) { overdue = ms; }
int ProjectWriter::untilHeldUp() const { return int(std::max<qint64>(0, overdueMs() - heldFor())); }

ProjectWriter::ProjectWriter(QObject* parent) : QObject(parent) {}

ProjectWriter::~ProjectWriter() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
        held_ = false;
    }
    changed_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void ProjectWriter::add(const QString& kind, Step write, Step told, Queue queue) {
    {
        std::lock_guard lock(mutex_);
        if (queue == Queue::InPlace) std::erase_if(waiting_, [&](const Job& j) { return j.kind == kind; });
        waiting_.push_back({kind, std::move(write), std::move(told), std::chrono::steady_clock::now()});
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    }
    changed_.notify_all();
}

void ProjectWriter::drop(const QString& kind) {
    std::lock_guard lock(mutex_);
    std::erase_if(waiting_, [&](const Job& j) { return j.kind == kind; });
}

bool ProjectWriter::busy() const {
    std::lock_guard lock(mutex_);
    return writing_ || !waiting_.empty() || !written_.empty();
}

void ProjectWriter::hold(bool on) {
    {
        std::lock_guard lock(mutex_);
        held_ = on;
    }
    changed_.notify_all();
}

void ProjectWriter::run() {
    std::unique_lock lock(mutex_);
    for (;;) {
        changed_.wait(lock, [this] { return stop_ || (!held_ && !waiting_.empty()); });
        if (waiting_.empty()) return;  // (told to stop, and everything asked for is written)
        Job job = std::move(waiting_.front());
        waiting_.pop_front();
        writing_ = true;
        writingAsked_ = job.asked;
        lock.unlock();
        job.write();
        job.write = {};  // (its copy of the project let go here, not on the window's thread)
        lock.lock();
        writing_ = false;
        if (job.told) {
            written_.push_back(std::move(job.told));
            QMetaObject::invokeMethod(this, [this] { tell(); }, Qt::QueuedConnection);
        }
        changed_.notify_all();
    }
}

void ProjectWriter::tell() {
    // One at a time: what is told may open a message and run events, and the next be told from there.
    const QPointer<ProjectWriter> alive(this);
    for (;;) {
        Step next;
        {
            std::lock_guard lock(mutex_);
            if (written_.empty()) return;
            next = std::move(written_.front());
            written_.pop_front();
        }
        next();
        if (!alive) return;
    }
}

void ProjectWriter::wait() {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [this] { return !writing_ && waiting_.empty(); });
}

bool ProjectWriter::wait(int ms) {
    std::unique_lock lock(mutex_);
    return changed_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return !writing_ && waiting_.empty(); });
}

void ProjectWriter::finish() {
    finish(overdueMs(), [this] {
        wait();
        return true;
    });
}

bool ProjectWriter::finish(int ms, const std::function<bool()>& heldUp) {
    const QPointer<ProjectWriter> alive(this);
    for (;;) {
        if (!wait(ms)) {
            const bool goOn = heldUp();
            if (!alive) return true;
            if (!goOn) return false;
        }
        {
            std::lock_guard lock(mutex_);
            if (writing_ || !waiting_.empty()) continue;  // (asked for since)
            if (written_.empty()) return true;
        }
        tell();
        if (!alive) return true;
    }
}

qint64 ProjectWriter::heldFor() const {
    std::lock_guard lock(mutex_);
    if (!writing_ && waiting_.empty()) return 0;
    const auto asked = writing_ ? writingAsked_ : waiting_.front().asked;
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - asked).count();
}

void ProjectWriter::leave(std::shared_ptr<ProjectWriter> writer) {
    if (!writer || writer->wait(0)) return;
    static auto* const left = new std::vector<std::shared_ptr<ProjectWriter>>;  // (never destroyed: that would wait)
    left->push_back(std::move(writer));
}

}  // namespace montage
