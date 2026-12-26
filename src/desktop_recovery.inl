// SPDX-License-Identifier: GPL-3.0-or-later
// Unsaved work is copied to a per-user folder in the background. It never touches the project file.

// Held while an editor owns a recovery file, and released by the system when that process ends.
class RecoveryLock {
public:
    RecoveryLock() = default;
    RecoveryLock(const RecoveryLock&) = delete;
    RecoveryLock& operator=(const RecoveryLock&) = delete;
    ~RecoveryLock() { release(); }

    bool acquire(const std::filesystem::path& path) {
        release();
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        return handle_ != INVALID_HANDLE_VALUE;
#else
        file_ = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (file_ >= 0 && ::flock(file_, LOCK_EX | LOCK_NB) == 0) {
            path_ = path;
            return true;
        }
        if (file_ >= 0) ::close(file_);
        file_ = -1;
        return false;
#endif
    }

    void release() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
#else
        if (file_ < 0) return;
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
        ::close(file_);
        file_ = -1;
#endif
    }

private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int file_ = -1;
    std::filesystem::path path_;
#endif
};

struct RecoveryOffer {
    std::string id, name, project;
    std::int64_t saved_at{};
};

class Recovery {
public:
    explicit Recovery(Session& session) : session_(session) {}

    void start(std::filesystem::path directory) {
        directory_ = std::move(directory);
        if (directory_.empty()) return;
        if (const auto* seconds = std::getenv("MESHSHADE_RECOVERY_SECONDS"))
            interval_ = std::max(.1, std::atof(seconds));
        settle_ = std::min(10., interval_);
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(directory_, ec)) {
            if (entry.path().extension() != ".json") continue;
            const auto id = cymcp::path_utf8(entry.path().stem());
            RecoveryLock probe;
            if (!std::filesystem::is_regular_file(file(id, ".meshshade"), ec) || !probe.acquire(file(id, ".lock"))) continue;
            try {
                const auto info = read_json(entry.path(), 64 * 1024);
                offers.push_back({id, info.value("name", "Untitled scene"), info.value("project", ""),
                                  info.value("saved_at", std::int64_t{})});
            } catch (const std::exception&) {
                offers.push_back({id, "Untitled scene", {}, 0});
            }
        }
        std::ranges::sort(offers, std::greater{}, &RecoveryOffer::saved_at);
    }

    std::vector<RecoveryOffer> offers;

    std::filesystem::path document(const RecoveryOffer& offer) const { return file(offer.id, ".meshshade"); }

    void discard(std::size_t index) {
        const auto id = offers.at(index).id;
        offers.erase(offers.begin() + static_cast<std::ptrdiff_t>(index));
        erase(id, true);
    }

    // Continue in the restored file. It stays valid until the next copy replaces it.
    void adopt(const std::string& id) {
        std::erase_if(offers, [&](const RecoveryOffer& offer) { return offer.id == id; });
        finish_copy(true);
        if (!id_.empty()) erase(id_, true);
        id_ = lock_.acquire(file(id, ".lock")) ? id : std::string{};
        written_ = 0;
        on_disk_ = !id_.empty();
    }

    void tick(double now, std::uint64_t stamp, bool modified, const std::string& name, const std::filesystem::path& project) {
        if (directory_.empty()) return;
        finish_copy(false);
        if (copy_.valid()) return;
        if (!modified) {
            dirty_since_.reset();
            if (on_disk_) erase(id_, false);
            on_disk_ = false;
            return;
        }
        if (!dirty_since_) dirty_since_ = now;
        if (stamp == written_ || now < next_ || now < *dirty_since_ + settle_) return;
        started_ = now;
        begin(name, project);
        copy_ = std::async(std::launch::async, [this, info = info_] { return write(info); });
    }

    // Before a fatal exit: wait for the last edit to reach the disk.
    bool save_now(const std::string& name, const std::filesystem::path& project) {
        if (directory_.empty()) return false;
        finish_copy(true);
        if (session_.document_stamp() == written_ && on_disk_) return true;
        begin(name, project);
        written_ = write(info_);
        on_disk_ = true;
        return true;
    }

    // The user saved or discarded this document, so nothing is left to restore.
    void finish() {
        finish_copy(true);
        if (!id_.empty()) erase(id_, true);
        id_.clear();
        lock_.release();
        directory_.clear();
    }

    std::string error;

private:
    std::filesystem::path file(const std::string& id, const char* extension) const { return directory_ / (id + extension); }

    void begin(const std::string& name, const std::filesystem::path& project) {
        if (id_.empty()) {
            std::filesystem::create_directories(directory_);
            id_ = cymcp::random_token(16);
            if (!lock_.acquire(file(id_, ".lock"))) throw std::runtime_error("Could not reserve a recovery file");
        }
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        info_ = {{"name", name}, {"project", cymcp::path_utf8(project)},
                 {"saved_at", std::chrono::duration_cast<std::chrono::seconds>(now).count()}};
    }

    std::uint64_t write(const Json& info) const {
        const auto stamp = session_.save_copy(file(id_, ".meshshade"));
        write_json(file(id_, ".json"), info, 64 * 1024);
        return stamp;
    }

    void finish_copy(bool wait) {
        if (!copy_.valid() || (!wait && copy_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return;
        try {
            written_ = copy_.get();
            on_disk_ = true;
            error.clear();
        } catch (const std::exception& failure) { error = to_utf8(failure.what()); }
        // Large documents take longer to write, so copy them less often.
        const auto now = glfwGetTime();
        next_ = now + std::clamp((now - started_) * 20, interval_, std::max(interval_, 600.));
    }

    // Textures of a restored document are read from its asset folder until the editor closes.
    void erase(const std::string& id, bool assets) const {
        std::error_code ignored;
        std::filesystem::remove(file(id, ".json"), ignored);
        std::filesystem::remove(file(id, ".meshshade"), ignored);
        if (assets) std::filesystem::remove_all(file(id, ".assets"), ignored);
        else for (const auto& entry : std::filesystem::directory_iterator(file(id, ".assets"), ignored))
            if (entry.path().extension() == ".bin") std::filesystem::remove(entry.path(), ignored);
    }

    Session& session_;
    std::filesystem::path directory_;
    std::string id_;
    RecoveryLock lock_;
    Json info_;
    std::uint64_t written_{};
    bool on_disk_{};
    double interval_ = 60, settle_ = 10, next_{}, started_{};
    std::optional<double> dirty_since_;
    std::future<std::uint64_t> copy_;
};
