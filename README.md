# iso8583_wk10

Dependencies:
Boost 1.83

Executable location:
build/

Reproducible build steps:
Build with CMakeLists.txt

Invocation:
./gateway 0.0.0.0:8500 127.0.0.1:8600

Architecture:


1. Why can one recv() return only part of an ISO 8583 message?
2. What is the difference between the listening socket and an accepted socket?
3. Why does a successful send() not always mean that all requested bytes were sent?
4. How can the gateway serve several long-lived client connections concurrently?
5. When one authorizer connection fails, what should happen to the other active clients?