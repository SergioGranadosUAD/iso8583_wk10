#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <ctime>
#include <cstdlib>
#include <cstdint>
#include <memory>
namespace payment_gateway {
namespace {
std::string now_utc() {
    const auto t=std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t,&tm);
    char buffer[32];
    std::strftime(buffer,sizeof(buffer),"%Y-%m-%dT%H:%M:%SZ",&tm);
    return buffer;
}
std::string transaction_date(const std::string& mmdd) {
    if(mmdd.size()!=4 || mmdd.find_first_not_of("0123456789")!=std::string::npos)
        throw DatabaseError("invalid transaction date");
    const int mm=std::stoi(mmdd.substr(0,2)),dd=std::stoi(mmdd.substr(2,2));
    if(mm<1||mm>12||dd<1||dd>31)throw DatabaseError("invalid transaction date");
    std::time_t current=std::time(nullptr);
    std::tm now{};gmtime_r(&current,&now);
    std::tm candidate=now;
    candidate.tm_mon=mm-1;candidate.tm_mday=dd;
    candidate.tm_hour=12;candidate.tm_min=0;candidate.tm_sec=0;
    candidate.tm_isdst=0;
    std::time_t timestamp=timegm(&candidate);
    if(timestamp>current+15552000) candidate.tm_year-=1;
    else if(timestamp<current-15552000)candidate.tm_year+=1;
    candidate.tm_hour=12;
    timestamp=timegm(&candidate);
    std::tm checked{};gmtime_r(&timestamp,&checked);
    if(checked.tm_mon!=mm-1||checked.tm_mday!=dd)throw DatabaseError("invalid transaction date");
    char result[11];std::strftime(result,sizeof(result),"%Y-%m-%d",&checked);
    return result;
}
std::string right_trim(std::string v) {
    while(!v.empty() && v.back()==' ')v.pop_back();
    return v;
}
}
void Session::record_transaction(const ParsedMessage& msg, const char* direction, int* response_code) {
    if(!database_)return;
    static constexpr struct {const char* req;const char* response;const char* op;} types[]={
        {"0100","0110","AUTHORIZATION"},
        {"0200","0210","FINANCIAL"},
        {"0220","0230","ADVICE"},
        {"0420","0430","REVERSAL"}
    };
    const bool is_request=std::string(direction)=="request";
    const char* operation=nullptr;
    for(const auto& type:types){
        if(msg.mti==(is_request?type.req:type.response)) {operation=type.op;break;}
    }
    if(!operation)return;
    if(!msg.present[11]||!msg.present[37]||!msg.present[13])return;
    const std::string& stan=msg.fields[11];
    const std::string& rrn=msg.fields[37];
    const std::string day=transaction_date(msg.fields[13]);
    auto tx=database_->begin_transaction();
    if(is_request){
        auto existing=database_->prepare(
            "SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation LIMIT 1");
        existing.bind(":stan",std::string_view(stan));
        existing.bind(":rrn",std::string_view(rrn));
        existing.bind(":day",std::string_view(day));
        existing.bind(":operation",std::string_view(operation));
        if(existing.step()) {tx.commit();return;}
        if(!msg.present[4])return;
        const auto amount=static_cast<std::int64_t>(std::stoll(msg.fields[4]));
        auto insert=database_->prepare(
            "INSERT INTO transactions(stan,rrn,transaction_date,cardholder_ref,merchant_ref,"
            "operation,amount_minor,currency,status,outcome_code,created_at,completed_at) "
            "VALUES(:stan,:rrn,:day,NULL,:merchant,:op,:amount,:currency,:status,:outcome_code,:created,:completed_at)");
        
        // Determine the status and outcome code based on the response code
        std::string status = "PENDING";
        std::string outcome_code = "NULL";
        std::string completed_at = "NULL";
        if(response_code) {
            if(*response_code != 0) {
                status = "DECLINED";
                outcome_code = std::to_string(*response_code);
                if(outcome_code.size() == 1) {
                    outcome_code.insert(outcome_code.begin(), '0');
                }
                completed_at = now_utc();
            }
        }

        insert.bind(":stan",std::string_view(stan));
        insert.bind(":rrn",std::string_view(rrn));
        insert.bind(":day",std::string_view(day));
        insert.bind(":merchant",std::string_view(msg.present[42]?right_trim(msg.fields[42]):""));
        insert.bind(":op",std::string_view(operation));
        insert.bind(":amount",amount);
        insert.bind(":currency",std::string_view(msg.present[49]?msg.fields[49]:""));
        insert.bind(":outcome_code",std::string_view(outcome_code));
        insert.bind(":status",std::string_view(status));
        insert.bind(":completed_at",std::string_view(completed_at));
        const std::string received=now_utc();
        insert.bind(":created",std::string_view(received));
        (void)insert.step();
    } else {
        if(!msg.present[39])return;
        auto update=database_->prepare(
            "UPDATE transactions SET status=:status, outcome_code=:code,completed_at=:completed "
            "WHERE id=(SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation ORDER BY id DESC LIMIT 1) "
            "AND status='PENDING'");
        const std::string status=msg.fields[39]=="00"?"APPROVED":"DECLINED";
        update.bind(":status",std::string_view(status));
        update.bind(":code",std::string_view(msg.fields[39]));
        const std::string completed=now_utc();
        update.bind(":completed",std::string_view(completed));
        update.bind(":stan",std::string_view(stan));
        update.bind(":rrn",std::string_view(rrn));
        update.bind(":day",std::string_view(day));
        update.bind(":operation",std::string_view(operation));
        (void)update.step();
    }
    tx.commit();
}

void Session::observe_frames(std::string& pending,const char* data,std::size_t size,const char* direction, std::vector<FrameDecision>* decisions) {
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

            // Record the transaction time
            const auto received_at = std::chrono::steady_clock::now();

            // Make policy checks
            int rc = verify_policy(message);

            try { record_transaction(message,direction,&rc); }
            catch(const std::exception& error){log(std::string("Database persistence failed: ")+error.what());}
            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));

            // Store the decision for later processing
            if(decisions) {
                decisions->push_back({pending.substr(0, header_size + length), message, rc, received_at});
            }

        } catch(const ParseError& error) {log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());}
        pending.erase(0,header_size+length);
    }
}
int Session::verify_policy(const ParsedMessage &msg)
{
    constexpr int max_amount = 1000000; // 10,000.00 in minor units

    if(msg.mti != "0100" && msg.mti != "0200") {
        // Only apply policy checks to authorization requests (MTI 0100) and financial requests (MTI 0200)
        return 0; // No policy violation
    }

    // Check for the presence of required fields: DE4 (Amount), DE2 (PAN), and DE42 (Merchant Identifier)
    if (!msg.present[4] || !msg.present[2] || !msg.present[42]) {
        return 30;
    }

    // Verify that the message complies with maximum amount policy.
    const int amount = std::stoi(msg.fields[4]);
    if (amount >= max_amount) {
        log("Policy violation: amount exceeds maximum limit");
        // RC 61: "Transaction amount exceeds the maximum allowed limit"
        return 61;
    }

    // Verify that the PAN is valid using the Luhn algorithm.
    const std::string& pan = msg.fields[2];
    int sum = 0;
    bool alternate = false;
    for (int i = static_cast<int>(pan.length()) - 1; i >= 0; --i) {
        int digit = pan[i] - '0';
        if (alternate) {
            digit *= 2;
            if (digit > 9) {
                digit -= 9;
            }
        }
        sum += digit;
        alternate = !alternate;
    }
    if (sum % 10 != 0) {
        log("Policy violation: invalid PAN (Luhn check failed)");
        // RC 14: "Invalid card number"
        return 14;
    }

    // Verify that the merchant identifier is in the allowed list.
    const std::string& merchant_ref = msg.fields[42];
    // Find the merchant_id in authorized_merchants, read from the database.
    if(database_ ) {
        auto stmt = database_->prepare("SELECT COUNT(*) FROM authorized_merchants WHERE merchant_ref = :merchant_ref");
        stmt.bind(":merchant_ref", std::string_view(merchant_ref));
        if (stmt.step()) {
            int64_t count = stmt.column_int64(0);
            if (count == 0) {
                log("Policy violation: unauthorized merchant identifier");
                // RC 03: "Invalid merchant identifier"
                return 03;
            }
        } else {
            log("Database error while verifying merchant identifier");
            // RC 96: "System malfunction"
            return 96;
        }
    } else {
        log("Database unavailable for merchant verification");
        // RC 96: "System malfunction"
        return 96;
    }

    // If all checks pass, return 0 indicating no policy violation.
    return 0;
}
void Session::queue_to_authorizer(const std::string &data)
{
    to_authorizer_queue_.push_back(std::move(data));
    write_next_to_authorizer();
}

void Session::write_next_to_authorizer()
{
    if (stopped_ || writing_authorizer_ || to_authorizer_queue_.empty()) return;

    writing_authorizer_ = true;
    auto self = shared_from_this();
    asio::async_write(authorizer_, asio::buffer(to_authorizer_queue_.front()),
        [self](const boost::system::error_code& error, std::size_t) {
            self->writing_authorizer_ = false;
            if (error) {
                self->stop();
                return;
            }
            self->to_authorizer_queue_.pop_front();
            self->write_next_to_authorizer();
        });
}

void Session::queue_to_client(const std::string &data)
{
    to_client_queue_.push_back(std::move(data));
    write_next_to_client();
}

void Session::write_next_to_client()
{
    if (stopped_ || writing_client_ || to_client_queue_.empty()) return;

    writing_client_ = true;
    auto self = shared_from_this();
    asio::async_write(client_, asio::buffer(to_client_queue_.front()),
        [self](const boost::system::error_code& error, std::size_t) {
            self->writing_client_ = false;
            if (error) {
                self->stop();
                return;
            }
            self->to_client_queue_.pop_front();
            self->write_next_to_client();
        });
}

std::string Session::make_local_response(const FrameDecision &decision)
{
    static const Iso8583Parser parser{};
    ParsedMessage response = decision.message;

    if (response.mti == "0100") response.mti = "0110";
    else if (response.mti == "0200") response.mti = "0210";
    else throw ComposeError("unsupported local-decline MTI");

    response.present[39] = true;
    response.fields[39] = std::to_string(decision.response_code);
    if (response.fields[39].size() == 1) {
        response.fields[39].insert(response.fields[39].begin(), '0');
    }

    const auto payload = parser.compose(response);
    if (payload.empty() || payload.size() > 65535) {
        throw ComposeError("response payload size out of range");
    }

    std::string frame;
    frame.reserve(payload.size() + 2);
    frame.push_back(static_cast<char>((payload.size() >> 8) & 0xff));
    frame.push_back(static_cast<char>(payload.size() & 0xff));
    frame += payload;
    return frame;
}

Session::Session(asio::io_context &io, tcp::endpoint destination)
    : client_(io), authorizer_(io), destination_(destination)
{
    const char* path=std::getenv("ISO8583_DB_PATH");
    if(path && *path) {
        try {database_=std::make_unique<Database>(path);}
        catch(const std::exception& error){log(std::string("Database unavailable: ")+error.what());}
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
            // Process the incoming data and determine if it should be forwarded to the authorizer
            std::vector<FrameDecision> decisions;
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request", &decisions);

            for (const auto& decision : decisions) {
                if (decision.response_code == 0) {
                    self->queue_to_authorizer(decision.original_frame); // Preserve exact request bytes
                } else {
                    auto response = self->make_local_response(decision);
                    self->queue_to_client(response);

                    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - decision.received_at).count();

                    log("request outcome = local_decline code = " +
                        std::to_string(decision.response_code) +
                        " latency_ms=" + std::to_string(elapsed));
                }
            }

            if (!self->stopped_) {
                self->read_client();
            }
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
            // No need to decide if a message is sent from the authorizer.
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
