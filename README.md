# ISO 8583 switch skeleton

## Dependencies:
Boost 1.83

## Executable location:
build/

## Reproducible build steps:
Build with CMakeLists.txt

## Invocation:
./gateway 0.0.0.0:8500 127.0.0.1:8600

## Architecture:
The same as the suggested architecture. The main thread has the listening socket, and every connection is sent to its own thread and works until it is disconnected. Each thread has a socket to both the client and the authorizer to pass the messages.

## Knowledge questions:
1. Why can one recv() return only part of an ISO 8583 message?
    Because a stream of information is sent, so recv only reads a part of it, and returns the data and the size read. It can read a portion of the message, the full message or even more than a message, and it is the programmers job to separate and interpret it.
2. What is the difference between the listening socket and an accepted socket?
    The listening socket, as the name implies, is on lookout for any incoming connections, and that is its only job. When a connection is established, a new accepted socket is created, whose job is maintaning the communication to said connection.
3. Why does a successful send() not always mean that all requested bytes were sent?
    Because it depends on the connection, the message may get fragmented and need several recv() to be able to read all the sent information.
4. How can the gateway serve several long-lived client connections concurrently?
    By using concurrency. By creating and assigning threads to every new connection each thread can handle an specific connection while being able to keep listening for more and processing other threads.
5. When one authorizer connection fails, what should happen to the other active clients?
    As they are in separate threads, they should never be affected. If a connection fails, it should be solved or dropped independently, while the rest of connections keep working as intended.