// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "proxy/application/make_proxy.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <format>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

namespace ttrally::proxy {

namespace {

constexpr std::int64_t kProgressSteps = 20; ///< progress lines per proxy (every 5 %)
constexpr std::size_t kQueuedFrames = 32;   ///< decoded frames waiting for the encoder
constexpr std::chrono::milliseconds kProgressInterval{250};

/// Decoded frames on their way from the decoding thread to the encoder. Either side can close
/// it: the decoder when all frames are delivered, the encoder when it fails.
class FrameQueue {
  public:
    /// Waits for room; false if the queue was closed.
    bool push(media::VideoFrame&& frame) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [this] { return closed_ || frames_.size() < kQueuedFrames; });
        if (closed_) {
            return false;
        }
        frames_.push_back(std::move(frame));
        changed_.notify_all();
        return true;
    }

    /// The next frame, or nothing once the queue is closed and empty.
    std::optional<media::VideoFrame> pop() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [this] { return closed_ || !frames_.empty(); });
        if (frames_.empty()) {
            return std::nullopt;
        }
        media::VideoFrame frame = std::move(frames_.front());
        frames_.pop_front();
        changed_.notify_all();
        return frame;
    }

    void close() {
        const std::lock_guard lock(mutex_);
        closed_ = true;
        changed_.notify_all();
    }

  private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<media::VideoFrame> frames_;
    bool closed_ = false;
};

/// Hands the decoded frames of a section to its writer in order, filling frames the decoder
/// skipped.
class FrameSequence {
  public:
    FrameSequence(ProxyWriter& writer, Section section)
        : writer_(writer), section_(section), next_(section.first) {}

    void add(media::VideoFrame&& frame) {
        if (frame.index < next_ || frame.index > section_.last) {
            return; // never expected: frames come in order and within the section
        }
        // Frames before the first delivered one take its picture, later gaps their predecessor's
        while (next_ < frame.index) {
            write(last_ ? *last_ : frame);
            ++filled_;
        }
        write(frame);
        last_ = std::move(frame);
    }

    /// Fills the frames after the last delivered one.
    void complete() {
        if (!last_) {
            throw std::runtime_error(std::format(
                "no frame between {} and {} could be decoded", section_.first, section_.last));
        }
        while (next_ <= section_.last) {
            write(*last_);
            ++filled_;
        }
    }

    [[nodiscard]] std::int64_t filled() const { return filled_; }

    /// Frames written so far, read by the progress report from another thread.
    std::atomic<std::int64_t>* counter = nullptr;

  private:
    void write(const media::VideoFrame& frame) {
        writer_.write(frame);
        ++next_;
        if (counter != nullptr) {
            ++*counter;
        }
    }

    ProxyWriter& writer_;
    Section section_;
    std::int64_t next_;
    std::int64_t filled_ = 0;
    std::optional<media::VideoFrame> last_;
};

/// Makes one section with a decoder: the decoder runs on its own thread, the frames are encoded
/// on the calling thread, so decoding and encoding overlap. Returns the frames filled in.
std::int64_t make_section(media::FrameDecoder& decoder, ProxyWriter& writer, Section section,
                          std::atomic<std::int64_t>& written, const std::atomic<bool>& stop) {
    FrameSequence sequence(writer, section);
    sequence.counter = &written;
    FrameQueue queue;
    std::exception_ptr decode_error;
    std::thread decoding([&] {
        try {
            decoder.decode(section.first, section.last, [&](media::VideoFrame&& frame) {
                return !stop && queue.push(std::move(frame));
            });
        } catch (...) {
            decode_error = std::current_exception();
        }
        queue.close();
    });
    try {
        while (auto frame = queue.pop()) {
            if (stop) {
                break;
            }
            sequence.add(std::move(*frame));
        }
    } catch (...) {
        queue.close(); // stops the decoding thread
        decoding.join();
        throw;
    }
    queue.close();
    decoding.join();
    if (decode_error) {
        std::rethrow_exception(decode_error);
    }
    if (stop) {
        return 0; // another section failed: this one is not needed any more
    }
    sequence.complete();
    writer.finish();
    return sequence.filled();
}

/// A decoder taking sections one after the other until none is left.
struct Worker {
    std::unique_ptr<media::FrameDecoder> decoder;
    std::int64_t filled = 0;
    std::exception_ptr error;
};

} // namespace

std::vector<Section> split_into_sections(std::int64_t frame_count, std::size_t wanted,
                                         std::int64_t min_frames) {
    const std::int64_t most = std::max<std::int64_t>(1, frame_count / std::max<std::int64_t>(1, min_frames));
    const std::int64_t count =
        std::clamp<std::int64_t>(static_cast<std::int64_t>(wanted), 1, most);
    std::vector<Section> sections;
    for (std::int64_t i = 0; i < count; ++i) {
        sections.push_back({frame_count * i / count, frame_count * (i + 1) / count - 1});
    }
    return sections;
}

void MakeProxy::run(const ProxyRequest& request) {
    const auto started = std::chrono::steady_clock::now();
    const media::FrameOutput output{.height = kProxyHeight};
    std::vector<Worker> workers(1);
    workers[0].decoder =
        decoders_.open(request.original, request.timestamps, request.backend, output);
    const media::FrameDecoder& first = *workers[0].decoder;
    const std::int64_t count = first.frame_count();
    const media::FrameSize size = first.frame_size();
    const double fps = request.fps.value();
    const auto section_frames =
        std::max<std::int64_t>(1, std::llround(kSectionSeconds * fps));
    const std::vector<Section> sections = split_into_sections(
        count, static_cast<std::size_t>(std::max<std::int64_t>(1, count / section_frames)),
        section_frames / 2);

    // As many decoders as asked, plus the CPU helpers if the others are on the GPU, but never
    // more than there are sections
    const media::DecodeBackend backend = first.backend();
    const std::size_t helpers = backend == media::DecodeBackend::Cpu ? 0 : request.cpu_helpers;
    const std::size_t on_backend = std::max<std::size_t>(1, request.decoders);
    const std::size_t wanted = std::min(on_backend + helpers, sections.size());
    for (std::size_t i = 1; i < wanted; ++i) {
        workers.emplace_back();
        workers.back().decoder = decoders_.open(
            request.original, request.timestamps,
            i < on_backend ? backend : media::DecodeBackend::Cpu, output);
    }
    const std::size_t used_helpers = wanted > on_backend ? wanted - on_backend : 0;
    progress_.report(std::format(
        "Making the proxy {} ({}x{}, {} frames in {} sections, {} decoders {}{})...",
        request.proxy.string(), size.width, size.height, count, sections.size(),
        wanted - used_helpers, media::to_string(backend),
        used_helpers > 0 ? std::format(" + {} cpu", used_helpers) : std::string()));

    auto file = files_.create(request.original, request.proxy, size, request.fps);
    std::atomic<std::size_t> next_section{0};
    std::atomic<std::int64_t> written{0};
    std::atomic<bool> stop{false};
    std::size_t running = workers.size();
    std::mutex mutex;
    std::condition_variable finished;
    std::vector<std::thread> threads;
    for (Worker& worker : workers) {
        threads.emplace_back([&, own = &worker] {
            try {
                for (std::size_t index = next_section++; index < sections.size() && !stop;
                     index = next_section++) {
                    auto writer = file->section(index, sections[index].first);
                    own->filled +=
                        make_section(*own->decoder, *writer, sections[index], written, stop);
                }
            } catch (...) {
                own->error = std::current_exception();
                stop = true; // the proxy cannot be completed: the others end too
            }
            const std::lock_guard lock(mutex);
            --running;
            finished.notify_all();
        });
    }
    const std::int64_t report_step = std::max<std::int64_t>(1, count / kProgressSteps);
    std::int64_t next_report = report_step;
    {
        std::unique_lock lock(mutex);
        while (running > 0) {
            finished.wait_for(lock, kProgressInterval);
            const std::int64_t done = written;
            if (done >= next_report && done < count && !stop) {
                const std::chrono::duration<double> elapsed =
                    std::chrono::steady_clock::now() - started;
                progress_.report(std::format("  {:3} % ({:.1f}x real time)", 100 * done / count,
                                             static_cast<double>(done) / fps /
                                                 std::max(elapsed.count(), 1e-3)));
                next_report = (done / report_step + 1) * report_step;
            }
        }
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    std::int64_t filled = 0;
    for (const Worker& worker : workers) {
        if (worker.error) {
            std::rethrow_exception(worker.error);
        }
        filled += worker.filled;
    }
    file->join(sections.size());
    if (filled > 0) {
        progress_.report(std::format("Warning: {} frames could not be decoded; the proxy shows "
                                     "the frame before them instead",
                                     filled));
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    progress_.report(std::format("Proxy done ({:.1f}x real time).",
                                 static_cast<double>(count) / fps / elapsed.count()));
}

} // namespace ttrally::proxy
