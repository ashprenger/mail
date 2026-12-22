// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// Raw-DEFLATE (RFC 1951) wrapper for the IMAP COMPRESS=DEFLATE extension (RFC 4978).
// Inflates incoming compressed bytes into a plain buffer and deflates outgoing writes with Z_SYNC_FLUSH; falls back
// to the inner tcp_stream before compression is enabled.
//

#include "compress_stream.h"

#include <array>
#include <boost/asio.hpp>

namespace ashprenger::mail::imap::detail {
    compressed_stream::compressed_stream(std::shared_ptr<streams::tcp_stream> inner) : inner_(std::move(inner)) {}

    compressed_stream::~compressed_stream() {
        reset_compression();
    }

    void compressed_stream::reset_compression() {
        if (z_initialized_) {
            deflateEnd(&deflate_);
            inflateEnd(&inflate_);
            z_initialized_ = false;
        }
        compressed_ = false;
        plain_buffer_.clear();
        read_kind_ = read_kind::none;
        delimiter_.clear();
        need_ = 0;
        read_callback_ = nullptr;
        write_queue_.clear();
    }

    void compressed_stream::disconnect() {
        inner_->disconnect();
        reset_compression();
        inner_reading_ = false;
        writing_ = false;
    }

    // Starts raw DEFLATE (windowBits = -15) without the zlib/gzip header, as required by COMPRESS=DEFLATE.
    bool compressed_stream::enable_compression() {
        if (compressed_) return false;
        if (inner_->available() > 0) return false;
        deflate_ = {};
        inflate_ = {};
        if (deflateInit2(&deflate_, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
        if (inflateInit2(&inflate_, -15) != Z_OK) {
            deflateEnd(&deflate_);
            return false;
        }
        z_initialized_ = true;
        compressed_ = true;
        plain_buffer_.clear();
        return true;
    }

    std::size_t compressed_stream::available() const {
        return compressed_ ? plain_buffer_.size() : inner_->available();
    }

    std::string compressed_stream::take(const std::size_t size) {
        if (!compressed_) return inner_->take(size);
        const auto count = std::min(size, plain_buffer_.size());
        std::string result = plain_buffer_.substr(0, count);
        plain_buffer_.erase(0, count);
        return result;
    }

    void compressed_stream::async_read_until(const std::string_view delimiter, const transfer_cb_t& callback) {
        if (!compressed_) {
            inner_->async_read_until(delimiter, callback);
            return;
        }
        read_kind_ = read_kind::until;
        delimiter_.assign(delimiter);
        need_ = 0;
        read_callback_ = callback;
        pump_read();
    }

    void compressed_stream::async_read_exactly(const std::size_t size, const transfer_cb_t& callback) {
        if (!compressed_) {
            inner_->async_read_exactly(size, callback);
            return;
        }
        read_kind_ = read_kind::exactly;
        delimiter_.clear();
        need_ = size;
        read_callback_ = callback;
        pump_read();
    }

    bool compressed_stream::read_ready() const {
        if (read_kind_ == read_kind::until) return plain_buffer_.find(delimiter_) != std::string::npos;
        if (read_kind_ == read_kind::exactly) return plain_buffer_.size() >= need_;
        return false;
    }

    void compressed_stream::complete_read() {
        std::size_t bytes = need_;
        if (read_kind_ == read_kind::until) bytes = plain_buffer_.find(delimiter_) + delimiter_.size();
        auto callback = std::move(read_callback_);
        read_callback_ = nullptr;
        read_kind_ = read_kind::none;
        delimiter_.clear();
        need_ = 0;
        if (!callback) return;
        boost::asio::post(inner_->get_executor(), [callback = std::move(callback), bytes]() { callback({}, bytes); });
    }

    void compressed_stream::fail_read(const error_code& ec) {
        auto callback = std::move(read_callback_);
        read_callback_ = nullptr;
        read_kind_ = read_kind::none;
        delimiter_.clear();
        need_ = 0;
        if (!callback) return;
        boost::asio::post(inner_->get_executor(), [callback = std::move(callback), ec]() { callback(ec, 0); });
    }

    // Reads compressed chunks while the requested delimiter or exact size is not yet available in plain_buffer_.
    void compressed_stream::pump_read() {
        if (read_kind_ == read_kind::none || !compressed_) return;
        if (read_ready()) {
            complete_read();
            return;
        }
        if (inner_reading_) return;
        inner_reading_ = true;
        inner_->async_read_some(65536, [self = shared_from_this()](const error_code& ec, const std::string_view data) {
            self->inner_reading_ = false;
            if (ec) {
                self->fail_read(ec);
                return;
            }
            if (!self->inflate_feed(data)) {
                self->fail_read(boost::asio::error::invalid_argument);
                return;
            }
            if (self->plain_buffer_.size() > self->max_buffer_) {
                self->fail_read(boost::asio::error::message_size);
                return;
            }
            if (self->read_kind_ == read_kind::until && !self->read_ready() && self->plain_buffer_.size() > self->max_line_) {
                self->fail_read(boost::asio::error::message_size);
                return;
            }
            self->pump_read();
        });
    }

    // Inflates one network chunk into plain_buffer_; stops on a zlib error or the buffer limit.
    bool compressed_stream::inflate_feed(const std::string_view data) {
        inflate_.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
        inflate_.avail_in = static_cast<uInt>(data.size());
        std::array<unsigned char, 65536> out {};
        while (true) {
            inflate_.next_out = out.data();
            inflate_.avail_out = static_cast<uInt>(out.size());
            const int rc = inflate(&inflate_, Z_NO_FLUSH);
            const auto produced = out.size() - inflate_.avail_out;
            if (produced > 0) plain_buffer_.append(reinterpret_cast<const char*>(out.data()), produced);
            if (plain_buffer_.size() > max_buffer_) return true;
            if (rc == Z_STREAM_END) return true;
            if (rc != Z_OK && rc != Z_BUF_ERROR) return false;
            if (inflate_.avail_in == 0 && inflate_.avail_out != 0) break;
            if (rc == Z_BUF_ERROR && produced == 0) break;
        }
        return true;
    }

    // Compresses one complete IMAP command; Z_SYNC_FLUSH makes it immediately readable by the server.
    bool compressed_stream::deflate_append(const std::string& data, std::string& out) {
        deflate_.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
        deflate_.avail_in = static_cast<uInt>(data.size());
        std::array<unsigned char, 65536> buffer {};
        do {
            deflate_.next_out = buffer.data();
            deflate_.avail_out = static_cast<uInt>(buffer.size());
            const int rc = deflate(&deflate_, Z_SYNC_FLUSH);
            if (rc != Z_OK && rc != Z_BUF_ERROR) return false;
            const auto produced = buffer.size() - deflate_.avail_out;
            if (produced > 0) out.append(reinterpret_cast<const char*>(buffer.data()), produced);
        } while (deflate_.avail_out == 0 || deflate_.avail_in > 0);
        return true;
    }

    void compressed_stream::async_write(const std::shared_ptr<const std::string>& data, const transfer_cb_t& callback) {
        if (!compressed_) {
            inner_->async_write(data, callback);
            return;
        }
        write_queue_.push_back({data, callback});
        process_write();
    }

    // Writes compressed commands one at a time and reports the original (uncompressed) byte count to the caller.
    void compressed_stream::process_write() {
        if (writing_ || write_queue_.empty()) return;
        writing_ = true;
        write_item item = std::move(write_queue_.front());
        write_queue_.pop_front();
        std::string compressed_data;
        if (!deflate_append(*item.data, compressed_data)) {
            writing_ = false;
            const auto callback = item.callback;
            if (callback) boost::asio::post(inner_->get_executor(), [callback]() { callback(boost::asio::error::invalid_argument, 0); });
            process_write();
            return;
        }
        auto payload = std::make_shared<const std::string>(std::move(compressed_data));
        const auto original_size = item.data->size();
        inner_->async_write(payload, [self = shared_from_this(), item = std::move(item), original_size](const error_code& ec, std::size_t) mutable {
            self->writing_ = false;
            if (item.callback) item.callback(ec, original_size);
            self->process_write();
        });
    }
}
