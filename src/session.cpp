#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"

#include "database.hpp"
#include <charconv>
#include <cstdlib>
#include <string_view>

#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
namespace payment_gateway {
// Trim trailing spaces from a string. Return a new string.
std::string trim_right_spaces(std::string value) {
    while (!value.empty() && value.back() == ' ') value.pop_back();
    return value;
}

// Parse a decimal string into an integer. Return true on success.
bool parse_amount(const std::string& value, std::int64_t& amount) {
    if (value.empty()) return false;
    for (char c : value) {
        if (c < '0' || c > '9') return false;
    }

    const auto result = std::from_chars(
        value.data(), value.data() + value.size(), amount);
    return result.ec == std::errc{} &&
           result.ptr == value.data() + value.size();
}

// Persist the request message into the database. Only store if the MTI is
// one of the supported types and the required fields are present.
void persist_request(Database& database, const ParsedMessage& message) {
    const char* operation = nullptr;
    if (message.mti == "0100") operation = "AUTHORIZATION";
    else if (message.mti == "0200") operation = "PURCHASE";
    else if (message.mti == "0220") operation = "ADVICE";
    else if (message.mti == "0420") operation = "REVERSAL";
    else return;

    if (!message.present[11] || !message.present[13] ||
        !message.present[37]) {
        return;
    }

    auto statement = database.prepare(
        "INSERT INTO transactions "
        "(stan, rrn, transaction_date, cardholder_ref, merchant_ref, "
        "operation, amount_minor, currency, status, outcome_code, "
        "created_at, completed_at) "
        "VALUES (:stan, :rrn, :day, NULL, :merchant, :operation, :amount, "
        ":currency, 'PENDING', NULL, "
        "strftime('%Y-%m-%dT%H:%M:%fZ','now'), NULL)");

    statement.bind(":stan", message.fields[11]);
    statement.bind(":rrn", message.fields[37]);
    statement.bind(":day", message.fields[13]);
    statement.bind(":operation", operation);

    if (message.present[42]) {
        const auto merchant = trim_right_spaces(message.fields[42]);
        statement.bind(":merchant", merchant);
    } else {
        statement.bind_null(
            sqlite3_bind_parameter_index(nullptr, "")); // Replace as noted below.
    }

    std::int64_t amount = 0;
    if (message.present[4] && parse_amount(message.fields[4], amount)) {
        statement.bind(":amount", amount);
    } else {
        statement.bind_null(
            sqlite3_bind_parameter_index(nullptr, "")); // Replace as noted below.
    }

    if (message.present[49]) {
        statement.bind(":currency", message.fields[49]);
    } else {
        statement.bind_null(
            sqlite3_bind_parameter_index(nullptr, "")); // Replace as noted below.
    }

    statement.step();
}

// Persist the response message into the database. Only store if the MTI is
// one of the supported types and the required fields are present.
void persist_response(Database& database, const ParsedMessage& message) {
    if ((message.mti != "0110" && message.mti != "0210" &&
         message.mti != "0230" && message.mti != "0430") ||
        !message.present[11] || !message.present[13] ||
        !message.present[37] || !message.present[39]) {
        return;
    }

    const auto& outcome = message.fields[39];
    const auto status = outcome == "00" ? "APPROVED" : "DECLINED";

    auto statement = database.prepare(
        "UPDATE transactions "
        "SET outcome_code = :outcome, status = :status, "
        "completed_at = strftime('%Y-%m-%dT%H:%M:%fZ','now') "
        "WHERE id = ("
        "  SELECT id FROM transactions "
        "  WHERE stan = :stan AND rrn = :rrn "
        "    AND transaction_date = :day AND status = 'PENDING' "
        "  ORDER BY id DESC LIMIT 1"
        ")");

    statement.bind(":outcome", outcome);
    statement.bind(":status", status);
    statement.bind(":stan", message.fields[11]);
    statement.bind(":rrn", message.fields[37]);
    statement.bind(":day", message.fields[13]);
    statement.step();
}

void Session::observe_frames(std::string& pending,const char* data,std::size_t size,const char* direction) {
    constexpr std::size_t header_size=2;
    constexpr std::size_t max_frame_size=65535;
    pending.append(data,size);
    static const Iso8583Parser parser{};
    while(pending.size()>=header_size) {
        const auto b0=static_cast<unsigned char>(pending[0]);
        const auto b1=static_cast<unsigned char>(pending[1]);
        const std::size_t length=(static_cast<std::size_t>(b0)<<8U)|b1;
        if(length==0 || length>max_frame_size){log(std::string(direction)+" invalid frame length");pending.clear();return;}
        if(pending.size()-header_size<length)return;
        const std::string payload=pending.substr(header_size,length);
        try {
            const auto message=parser.parse(payload);
            // DAY 4 TODO: persist request/response business data here.
            // Read ISO8583_DB_PATH (same file across workers), own a per-worker
            // Database, and correlate by STAN + RRN + transaction_date.
            // Never block forwarding on SQLite failure or log sensitive fields.

            // Persist the request or response message into the database if available
            if (database_) {
                try {
                    if (std::string_view(direction) == "request") {
                        persist_request(*database_, message);
                    } else {
                        persist_response(*database_, message);
                    }
                } catch (const DatabaseError& error) {
                    log(std::string("SQLite persistence failed: ") + error.what());
                }
            }

            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));
        } catch(const ParseError& error) {log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());}
        pending.erase(0,header_size+length);
    }
}
Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) 
{
    const char* path = std::getenv("ISO8583_DB_PATH");
    if (path == nullptr || *path == '\0') {
        log("SQLite persistence disabled: ISO8583_DB_PATH is not set");
        return;
    }

    try {
        database_ = std::make_unique<Database>(path);
    } catch (const DatabaseError& error) {
        log(std::string("SQLite persistence unavailable: ") + error.what());
    }
}
tcp::socket& Session::client(){return client_;}
void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_,error);
    if(error){log("Authorizer connection failed: "+error.message());stop();return;}
    read_client();read_authorizer();
}
void Session::read_client() {
    auto self=shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->client_eof_=true;self->half_close(self->authorizer_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request");
            asio::async_write(self->authorizer_,asio::buffer(self->to_authorizer_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_client();
            });
        }
    });
}
void Session::read_authorizer() {
    auto self=shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->authorizer_eof_=true;self->half_close(self->client_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_responses_,self->to_client_.data(),bytes,"response");
            asio::async_write(self->client_,asio::buffer(self->to_client_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_authorizer();
            });
        }
    });
}
void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send,ignored);
}
void Session::finish_if_done(){if(client_eof_ && authorizer_eof_)stop();}
void Session::stop(){
    if(stopped_)return;
    stopped_=true;
    boost::system::error_code ignored;
    client_.close(ignored);
    authorizer_.close(ignored);
}
void serve_client(tcp::socket::native_handle_type fd,tcp::endpoint destination){
    try {
        asio::io_context io;
        auto session=std::make_shared<Session>(io,destination);
        boost::system::error_code error;
        session->client().assign(tcp::v4(),fd,error);
        if(error){::close(fd);throw std::runtime_error("Socket assignment: "+error.message());}
        session->start();io.run();
    }catch(const std::exception& error){log(std::string("Session failure: ")+error.what());}
}
}
