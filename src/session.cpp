#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include "database.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <chrono>
#include <ctime>
#include <cstdlib>

namespace payment_gateway {

void Session::observe_frames(std::string& pending, const char* data, std::size_t size, const char* direction) {
    constexpr std::size_t header_size = 2;
    constexpr std::size_t max_frame_size = 65535;
    pending.append(data, size);
    static const Iso8583Parser parser{};
    while (pending.size() >= header_size) {
        const auto b0 = static_cast<unsigned char>(pending[0]);
        const auto b1 = static_cast<unsigned char>(pending[1]);
        const std::size_t length = (static_cast<std::size_t>(b0) << 8U) | b1;
        if (length == 0 || length > max_frame_size) {
            log(std::string(direction) + " invalid frame length");
            pending.clear();
            return;
        }
        if (pending.size() - header_size < length) return;
        const std::string payload = pending.substr(header_size, length);
        try {
            const auto message = parser.parse(payload);
            
            if (message.mti == "0100" || message.mti == "0200" || message.mti == "0220" || message.mti == "0420") {
                try {
                    const char* db_path = std::getenv("ISO8583_DB_PATH");
                    if (db_path) {
                        Database db(db_path);
                        std::string stan = message.fields[11];
                        std::string rrn = message.fields[37];
                        std::string merchant = message.fields[42];
                        merchant.erase(merchant.find_last_not_of(' ') + 1);
                        std::int64_t amount = std::stoll(message.fields[4]);
                        std::string currency = message.fields[49];
                        std::string de13 = message.fields[13];
                        
                        auto now = std::chrono::system_clock::now();
                        std::time_t now_time = std::chrono::system_clock::to_time_t(now);
                        std::tm utc_tm = *std::gmtime(&now_time);
                        std::string year = std::to_string(utc_tm.tm_year + 1900);
                        std::string transaction_date = year + "-" + de13.substr(0,2) + "-" + de13.substr(2,2);
                        
                        char created_at[30];
                        std::strftime(created_at, sizeof(created_at), "%Y-%m-%dT%H:%M:%SZ", &utc_tm);
                        
                        std::string operation = (message.mti == "0100") ? "AUTHORIZATION" :
                                                (message.mti == "0200") ? "FINANCIAL" :
                                                (message.mti == "0220") ? "ADVICE" : "REVERSAL";
                        
                        auto tx = db.begin_transaction();
                        auto st = db.prepare("INSERT INTO transactions (stan, rrn, transaction_date, merchant_ref, operation, amount_minor, currency, status, created_at) VALUES (:stan, :rrn, :day, :merchant, :op, :amt, :curr, 'PENDING', :created)");
                        st.bind(":stan", stan);
                        st.bind(":rrn", rrn);
                        st.bind(":day", transaction_date);
                        st.bind(":merchant", merchant);
                        st.bind(":op", operation);
                        st.bind(":amt", amount);
                        st.bind(":curr", currency);
                        st.bind(":created", created_at);
                        st.step();
                        tx.commit();
                    }
                } catch (const std::exception& e) { log(std::string("DB error: ") + e.what()); }
            } else if (message.mti == "0110" || message.mti == "0210" || message.mti == "0230" || message.mti == "0430") {
                try {
                    const char* db_path = std::getenv("ISO8583_DB_PATH");
                    if (db_path) {
                        Database db(db_path);
                        std::string stan = message.fields[11];
                        std::string rrn = message.fields[37];
                        std::string de13 = message.fields[13];
                        
                        auto now = std::chrono::system_clock::now();
                        std::time_t now_time = std::chrono::system_clock::to_time_t(now);
                        std::tm utc_tm = *std::gmtime(&now_time);
                        std::string year = std::to_string(utc_tm.tm_year + 1900);
                        std::string transaction_date = year + "-" + de13.substr(0,2) + "-" + de13.substr(2,2);
                        
                        char completed_at[30];
                        std::strftime(completed_at, sizeof(completed_at), "%Y-%m-%dT%H:%M:%SZ", &utc_tm);
                        
                        std::string de39 = message.fields[39];
                        std::string status = (de39 == "00") ? "APPROVED" : "DECLINED";
                        
                        auto tx = db.begin_transaction();
                        auto st = db.prepare("UPDATE transactions SET status = :status, outcome_code = :de39, completed_at = :comp WHERE stan = :stan AND rrn = :rrn AND transaction_date = :day");
                        st.bind(":status", status);
                        st.bind(":de39", de39);
                        st.bind(":comp", completed_at);
                        st.bind(":stan", stan);
                        st.bind(":rrn", rrn);
                        st.bind(":day", transaction_date);
                        st.step();
                        if (db.changes() == 0) log("No matching transaction found for response");
                        tx.commit();
                    }
                } catch (const std::exception& e) { log(std::string("DB error: ") + e.what()); }
            }
            
            const auto count = std::count(message.present.begin(), message.present.end(), true);
            log(std::string(direction) + " ISO8583 MTI=" + message.mti + " fields=" + std::to_string(count));
        } catch (const ParseError& error) {
            log(std::string(direction) + " unparsed ISO8583 frame: " + error.what());
        }
        pending.erase(0, header_size + length);
    }
}

Session::Session(asio::io_context& io, tcp::endpoint destination)
    : client_(io), authorizer_(io), destination_(destination) {}

tcp::socket& Session::client() { return client_; }

void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_, error);
    if (error) { log("Authorizer connection failed: " + error.message()); stop(); return; }
    read_client(); read_authorizer();
}

void Session::read_client() {
    auto self = shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_), [self](const boost::system::error_code& error, std::size_t bytes) {
        if (self->stopped_) return;
        if (error == asio::error::eof) { self->client_eof_ = true; self->half_close(self->authorizer_); self->finish_if_done(); }
        else if (error) { self->stop(); }
        else {
            self->observe_frames(self->pending_requests_, self->to_authorizer_.data(), bytes, "request");
            asio::async_write(self->authorizer_, asio::buffer(self->to_authorizer_.data(), bytes), [self](const boost::system::error_code& write_error, std::size_t) {
                if (write_error) self->stop(); else if (!self->stopped_) self->read_client();
            });
        }
    });
}

void Session::read_authorizer() {
    auto self = shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_), [self](const boost::system::error_code& error, std::size_t bytes) {
        if (self->stopped_) return;
        if (error == asio::error::eof) { self->authorizer_eof_ = true; self->half_close(self->client_); self->finish_if_done(); }
        else if (error) { self->stop(); }
        else {
            self->observe_frames(self->pending_responses_, self->to_client_.data(), bytes, "response");
            asio::async_write(self->client_, asio::buffer(self->to_client_.data(), bytes), [self](const boost::system::error_code& write_error, std::size_t) {
                if (write_error) self->stop(); else if (!self->stopped_) self->read_authorizer();
            });
        }
    });
}

void Session::half_close(tcp::socket& socket) { boost::system::error_code ignored; socket.shutdown(tcp::socket::shutdown_send, ignored); }
void Session::finish_if_done() { if (client_eof_ && authorizer_eof_) stop(); }
void Session::stop() {
    if (stopped_) return; stopped_ = true; boost::system::error_code ignored;
    client_.close(ignored); authorizer_.close(ignored);
}
void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination) {
    try {
        asio::io_context io; auto session = std::make_shared<Session>(io, destination);
        boost::system::error_code error; session->client().assign(tcp::v4(), fd, error);
        if (error) { ::close(fd); throw std::runtime_error("Socket assignment: " + error.message()); }
        session->start(); io.run();
    } catch (const std::exception& error) { log(std::string("Session failure: ") + error.what()); }
}

} // namespace payment_gateway