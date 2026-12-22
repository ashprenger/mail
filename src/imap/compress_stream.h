// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

//
// The TCP/TLS stream of an IMAP connection with optional COMPRESS=DEFLATE (RFC 4978).
//

#ifndef ASHPRENGER_MAIL_IMAP_COMPRESS_STREAM_H
#define ASHPRENGER_MAIL_IMAP_COMPRESS_STREAM_H

#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <zlib.h>

#include <boost/system/error_code.hpp>
#include <ashprenger/streams.hpp>

namespace ashprenger::mail::imap::detail {
    class compressed_stream : public std::enable_shared_from_this<compressed_stream> {
    public:
        using error_code = boost::system::error_code;
        using transfer_cb_t = std::function<void(const error_code&, std::size_t)>;
        using upgrade_cb_t = std::function<void(const error_code&)>;

        explicit compressed_stream(std::shared_ptr<streams::tcp_stream> inner);
        ~compressed_stream();

        [[nodiscard]] std::shared_ptr<streams::tcp_stream> raw() const { return inner_; }
        [[nodiscard]] bool connected() const { return inner_->connected(); }
        [[nodiscard]] bool tls_active() const { return inner_->tls_active(); }
        [[nodiscard]] bool compressed() const { return compressed_; }
        [[nodiscard]] std::string channel_binding_server_end_point() const { return inner_->channel_binding_server_end_point(); }
        void set_max_line(const std::size_t size) { max_line_ = size; }
        void set_max_buffer_size(const std::size_t size) { max_buffer_ = size; }

        void disconnect();
        void async_upgrade_tls(const upgrade_cb_t& callback) { inner_->async_upgrade_tls(callback); }
        void async_read_until(std::string_view delimiter, const transfer_cb_t& callback);
        void async_read_exactly(std::size_t size, const transfer_cb_t& callback);
        [[nodiscard]] std::size_t available() const;
        std::string take(std::size_t size);
        void async_write(const std::shared_ptr<const std::string>& data, const transfer_cb_t& callback);

        // Starts raw DEFLATE (RFC 1951) in both directions; only when no data is waiting in the read buffer
        bool enable_compression();

    private:
        enum class read_kind { none, until, exactly };
        struct write_item {
            std::shared_ptr<const std::string> data;
            transfer_cb_t callback;
        };

        std::shared_ptr<streams::tcp_stream> inner_;
        bool compressed_ {false};
        bool z_initialized_ {false};
        std::size_t max_line_ {64 * 1024};
        std::size_t max_buffer_ {64 * 1024 * 1024 + 64 * 1024 + 1024};
        z_stream deflate_ {};
        z_stream inflate_ {};
        std::string plain_buffer_;
        read_kind read_kind_ {read_kind::none};
        std::string delimiter_;
        std::size_t need_ {0};
        transfer_cb_t read_callback_;
        bool inner_reading_ {false};
        bool writing_ {false};
        std::deque<write_item> write_queue_;

        void pump_read();
        [[nodiscard]] bool read_ready() const;
        void complete_read();
        void fail_read(const error_code& ec);
        [[nodiscard]] bool inflate_feed(std::string_view data);
        [[nodiscard]] bool deflate_append(const std::string& data, std::string& out);
        void process_write();
        void reset_compression();
    };
}

#endif //ASHPRENGER_MAIL_IMAP_COMPRESS_STREAM_H
