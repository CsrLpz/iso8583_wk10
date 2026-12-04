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
#include <chrono>
#include <arpa/inet.h>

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
bool luhn_valid(const std::string& pan) {
    int sum = 0;
    bool double_it = false;
    for (std::size_t i = pan.size(); i-- > 0;) {
        char c = pan[i];
        if (c < '0' || c > '9') return false;
        int digit = c - '0';
        if (double_it) {
            digit *= 2;
            if (digit > 9) digit -= 9;
        }
        sum += digit;
        double_it = !double_it;
    }
    return sum % 10 == 0;
}
} // namespace

void Session::record_transaction(const ParsedMessage& msg, const char* direction) {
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
            "VALUES(:stan,:rrn,:day,NULL,:merchant,:op,:amount,:currency,'PENDING',NULL,:created,NULL)");
        insert.bind(":stan",std::string_view(stan));
        insert.bind(":rrn",std::string_view(rrn));
        insert.bind(":day",std::string_view(day));
        insert.bind(":merchant",std::string_view(msg.present[42]?right_trim(msg.fields[42]):""));
        insert.bind(":op",std::string_view(operation));
        insert.bind(":amount",amount);
        insert.bind(":currency",std::string_view(msg.present[49]?msg.fields[49]:""));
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

void Session::observe_frames(std::string& pending,const char* data,std::size_t size,const char* direction) {
    constexpr std::size_t header_size=2;
    constexpr std::size_t max_frame_size=65535;
    pending.append(data,size);
    static const Iso8583Parser parser{};
    const bool is_request = std::string(direction) == "request";

    while(pending.size()>=header_size) {
        const auto b0=static_cast<unsigned char>(pending[0]);
        const auto b1=static_cast<unsigned char>(pending[1]);
        const std::size_t length=(static_cast<std::size_t>(b0)<<8U)|b1;
        
        if(length==0 || length>max_frame_size){
            log(std::string(direction)+" invalid frame length");
            pending.clear();
            stop(); 
            return;
        }
        if(pending.size()-header_size<length)return;
        
        const std::string payload=pending.substr(header_size,length);
        
        try {
            const auto message=parser.parse(payload);
            
            if (is_request && (message.mti == "0100" || message.mti == "0200")) {
                auto start = std::chrono::steady_clock::now();
                bool reject = false;
                std::string de39 = "";
                std::string reason = "";
                
                if (message.present[4]) {
                    std::int64_t amount = std::stoll(message.fields[4]);
                    if (amount >= 1000000) {
                        reject = true; de39 = "61"; reason = "amount_limit";
                    }
                } else { reject = true; de39 = "30"; reason = "missing_de4"; }

                if (!reject && message.present[2]) {
                    if (!luhn_valid(message.fields[2])) {
                        reject = true; de39 = "14"; reason = "luhn_fail";
                    }
                } else if (!reject && !message.present[2]) {
                    reject = true; de39 = "30"; reason = "missing_de2";
                }

                if (!reject && message.present[42] && database_) {
                    try {
                        auto tx = database_->begin_transaction();
                        auto st = database_->prepare("SELECT merchant_ref FROM authorized_merchants WHERE merchant_ref = :m");
                        st.bind(":m", std::string_view(right_trim(message.fields[42])));
                        if (!st.step()) {
                            reject = true; de39 = "03"; reason = "merchant_not_found";
                        }
                        tx.commit();
                    } catch (const std::exception& e) {
                        reject = true; de39 = "03"; reason = "merchant_db_error";
                        log(std::string("DB error during policy check: ") + e.what());
                    }
                } else if (!reject && !message.present[42]) {
                    reject = true; de39 = "30"; reason = "missing_de42";
                }

                                if (reject) {
                    ParsedMessage response;
                    response.mti = (message.mti == "0100") ? "0110" : "0210";
                    if (message.present[11]) { response.present[11] = true; response.fields[11] = message.fields[11]; }
                    if (message.present[37]) { response.present[37] = true; response.fields[37] = message.fields[37]; }
                    if (message.present[13]) { response.present[13] = true; response.fields[13] = message.fields[13]; }
                    response.present[39] = true;
                    response.fields[39] = de39;
                    
                    std::string composed = parser.compose(response);
                    uint16_t net_len = htons(static_cast<uint16_t>(composed.size()));
                    std::string framed_out(reinterpret_cast<const char*>(&net_len), 2);
                    framed_out += composed;
                    
                    if (database_) {
                        try {
                            auto tx = database_->begin_transaction();
                            std::string day = transaction_date(message.fields[13]);
                            auto ins = database_->prepare("INSERT INTO transactions (stan, rrn, transaction_date, merchant_ref, operation, amount_minor, currency, status, outcome_code, created_at, completed_at) VALUES (:stan, :rrn, :day, :merchant, :op, :amt, :curr, 'DECLINED', :de39, :created, :completed)");
                            ins.bind(":stan", std::string_view(message.fields[11]));
                            ins.bind(":rrn", std::string_view(message.fields[37]));
                            ins.bind(":day", std::string_view(day));
                            ins.bind(":merchant", std::string_view(message.present[42] ? right_trim(message.fields[42]) : ""));
                            ins.bind(":op", std::string_view(message.mti == "0100" ? "AUTHORIZATION" : "FINANCIAL"));
                            ins.bind(":amt", std::stoll(message.fields[4]));
                            ins.bind(":curr", std::string_view(message.present[49] ? message.fields[49] : ""));
                            ins.bind(":de39", std::string_view(de39));
                            std::string now = now_utc();
                            ins.bind(":created", std::string_view(now));
                            ins.bind(":completed", std::string_view(now));
                            ins.step();
                            tx.commit();
                        } catch (const std::exception& e) {
                            log(std::string("DB save failed: ") + e.what());
                        }
                    }

                    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
                    log("local_decline " + reason + " de39=" + de39 + " elapsed=" + std::to_string(elapsed) + "ms");
                    
                    // Write to client synchronously, then stop this read loop.
                    // The read_authorizer loop will continue to run.
                    asio::async_write(client_, asio::buffer(framed_out), [self=shared_from_this()](const boost::system::error_code& ec, std::size_t) {
                        if (!ec) {
                            self->read_client(); // Resume reading after write completes
                        }
                    });
                    
                    pending.erase(0, header_size + length);
                    return; // <--- Changed from 'continue' to 'return'
                }
            }

            try { record_transaction(message,direction); }
            catch(const std::exception& error){log(std::string("Database persistence failed: ")+error.what());}
            
            // FORWARDING: Only if not rejected
            if (is_request) {
                asio::async_write(authorizer_, asio::buffer(pending.substr(0, header_size + length)), [self=shared_from_this()](const boost::system::error_code& ec, std::size_t){});
            } else {
                asio::async_write(client_, asio::buffer(pending.substr(0, header_size + length)), [self=shared_from_this()](const boost::system::error_code& ec, std::size_t){});
            }

            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));

        } catch(const ParseError& error) {
            log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());
            if (is_request) {
                pending.erase(0, header_size + length);
                continue;
            }
        }
        
        pending.erase(0,header_size+length);
    }
}

Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) {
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

// IMPORTANT: We removed the blind forwarding from read_client and read_authorizer.
// observe_frames now handles the forwarding logic.
void Session::read_client() {
    auto self=shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->client_eof_=true;self->half_close(self->authorizer_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request");
            if(!self->stopped_) self->read_client(); // <--- Keep this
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
            if(!self->stopped_) self->read_authorizer();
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
} // namespace payment_gateway