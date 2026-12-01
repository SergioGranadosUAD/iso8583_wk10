#include <iostream>
#include <string>
#include <thread>
#include <boost/asio.hpp>

#include "logger.hpp"

const int kMaxConnections = 100;

using ErrorCode = boost::system::error_code;
using IPAddress = boost::asio::ip::address;
using TCPEndpoint = boost::asio::ip::tcp::endpoint;
using TCPAcceptor = boost::asio::ip::tcp::acceptor;
using TCPSocket = boost::asio::ip::tcp::socket;
using IOContext = boost::asio::io_context;
using ASIOBuffer = boost::asio::mutable_buffer;
using boost::asio::ip::make_address_v4;
using boost::asio::write;

using String = std::string;
using Thread = std::thread;
template <typename T>
using Vector = std::vector<T>;

using std::stoi;

bool
ParseIPv4Endpoint(const String& input, TCPEndpoint& outEP)
{
    auto colonPos = input.find(':');
    if (colonPos == String::npos) {
        return false;
    }

    String ip_str = input.substr(0, colonPos);
    String port_str = input.substr(colonPos + 1);

    ErrorCode ec;
    auto ipv4 = make_address_v4(ip_str, ec);

    if (ec) {
        return false;
    }

    try {
        size_t idx = 0;
        int port = stoi(port_str, &idx);
        
        if (idx != port_str.size() || port < 1 || port > 65535) {
            return false;
        }

        outEP = TCPEndpoint(ipv4, static_cast<unsigned short>(port));
        Logger::log("INFO", "Parsed endpoint: " + outEP.address().to_string() + ":" + std::to_string(outEP.port()));
        return true;
    } catch (...) {
        return false;
    }
}

void
HandleConnection(TCPSocket clientSocket, TCPSocket authorizerSocket)
{
    char buffer[1024];
    // Read from the client socket and write to both client and authorizer socket in a loop.
    while(true) {
        ErrorCode ec;
        size_t bytesRead = clientSocket.read_some(boost::asio::buffer(buffer), ec);
        if(ec) {
            Logger::log("ERROR", "Error reading from client socket: " + ec.message());
            break;
        }

        Logger::log("INFO", "Read " + std::to_string(bytesRead) + " bytes from client socket.");

        write(authorizerSocket, boost::asio::buffer(buffer, bytesRead), ec);
        if(ec) {
            Logger::log("ERROR", "Error writing to authorizer socket: " + ec.message());
            break;
        }

        bytesRead = authorizerSocket.read_some(boost::asio::buffer(buffer), ec);
        if(ec) {
            Logger::log("ERROR", "Error reading from authorizer socket: " + ec.message());
            break;
        }

        Logger::log("INFO", "Read " + std::to_string(bytesRead) + " bytes from authorizer socket.");

        write(clientSocket, boost::asio::buffer(buffer, bytesRead), ec);
        if(ec) {
            Logger::log("ERROR", "Error writing to client socket: " + ec.message());
            break;
        }

        // Check if the client socket is still open
        if(!clientSocket.is_open()) {
            Logger::log("INFO", "Client socket closed. Ending connection handling.");
            break;
        }
    }
}

int main(int argc, char* argv[]) {
    if(argc != 3) {
        Logger::log("ERROR", "Insufficient arguments. Usage: ./gateway <IP ADDR 1> <IP ADDR 2>");
        return 0;
    }

    TCPEndpoint listeningEP;
    TCPEndpoint authorizerEP;

    IOContext ioContext;

    //Verify and parse the provided IP addresses
    for(int i = 2; i <= argc; ++i) {
        String ipAddress = argv[i - 1];
        if(!ParseIPv4Endpoint(ipAddress, (i == 2) ? listeningEP : authorizerEP)){
            Logger::log("ERROR", "Invalid IP address: " + std::string(argv[i]));
            return 0;
        }
    }

    // Start listening for incoming connections
    TCPAcceptor acceptor(ioContext, listeningEP);
    while (true) {
        TCPSocket clientSocket(ioContext);
        TCPSocket authorizerSocket(ioContext);

        // Accept a new client connection and connect to the authorizer
        acceptor.accept(clientSocket);
        authorizerSocket.connect(authorizerEP);

        // If both sockets are open, log the connection and handle it in a new thread
        if(clientSocket.is_open() && authorizerSocket.is_open()) {
            Logger::log("INFO", "Accepted connection from: " + clientSocket.remote_endpoint().address().to_string());
            Thread connectionThread(HandleConnection, std::move(clientSocket), std::move(authorizerSocket));
            connectionThread.detach();
        } else {
            Logger::log("ERROR", "Failed to accept connection or connect to authorizer.");
        }
    }
}
