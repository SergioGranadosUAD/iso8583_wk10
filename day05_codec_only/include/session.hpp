#pragma once
#include <boost/asio.hpp>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <memory>
#include <deque>
#include <chrono>
#include "database.hpp"
#include "iso8583_parser.hpp"
namespace payment_gateway {
namespace asio = boost::asio;
using tcp = asio::ip::tcp;

struct FrameDecision {
    std::string original_frame;
    ParsedMessage message;
    int response_code;
    std::chrono::steady_clock::time_point received_at;
};

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(asio::io_context& io, tcp::endpoint destination);
    tcp::socket& client();
    void start();
private:
    void record_transaction(const ParsedMessage& msg, const char* direction, int* response_code = nullptr);
    void read_client();
    void read_authorizer();
    static void half_close(tcp::socket& socket);
    void finish_if_done();
    void stop();
    // Added a new parameter to store the decisions for each frame
    void observe_frames(std::string& pending, const char* data, std::size_t size, const char* direction, std::vector<FrameDecision>* decisions = nullptr);

    // Verify that the message complies with the policy rules. Returns response code.
    int verify_policy(const ParsedMessage& msg);

    // Queue and write functions for authorizer and client
    void queue_to_authorizer(const std::string& data);
    void write_next_to_authorizer();
    void queue_to_client(const std::string& data);
    void write_next_to_client();

    std::string make_local_response(const FrameDecision& decision);

    std::unique_ptr<Database> database_;
    tcp::socket client_;
    tcp::socket authorizer_;
    tcp::endpoint destination_;
    std::array<char,16384> to_authorizer_{};
    std::array<char,16384> to_client_{};
    std::string pending_requests_;
    std::string pending_responses_;
    bool client_eof_ = false;
    bool authorizer_eof_ = false;
    bool stopped_ = false;

    // Queues for outgoing data to authorizer and client
    std::deque<std::string> to_authorizer_queue_;
    std::deque<std::string> to_client_queue_;
    bool writing_authorizer_ = false;
    bool writing_client_ = false;

    
};
void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination);
}
