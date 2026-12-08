## Reproduction steps
Run the authorizer in one terminal:
```sh
python simulator/server.py --host 127.0.0.1 --port 8583 --spec simulator/specs/nibss-v1.16.json --rules simulator/rules/nibss-rules.json --framing binary-2 --timeout 300
```
The gateway in a second terminal:
```sh
ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" ISO8583_UPSTREAM_TIMEOUT_MS=30000 gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```
And run the failing test script in another terminal:
```sh
python simulator/client.py --host 127.0.0.1 --port 8584 --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
```

## Investigation
First, I ran both test scripts, the baseline and the failing test scripts and compared the logs. In there, I found that the connection was on standby, and that the full data did not reach the frame of the expected message:
```
[2026-12-08T20:35:20.236] CLIENT CONNECTION ERROR: connection closed before the complete frame arrived
```
From the side of the authorizer there were no logs, so the message did not reach, discarding that the issue was on this level.
Then I tried to check that both listeners were correctly set and that their connections were established.
```sh
ss -ltnp | grep -E ':8583|:8584'
```
After confirming that the connection was correct, I proceeded to run both tests again, this time attaching strace to the gateway (Had to run the gateway through strace due to docker permission issues):
```sh
strace -f -tt -e trace=connect,poll,getsockopt,shutdown,close \
  -o /tmp/gateway.strace \
  env ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" \
  ISO8583_UPSTREAM_TIMEOUT_MS=30000 \
  gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```
The baseline showed nothing unusual on the logs (gateway.strace), meanwhile on the faulty test it shown the following logs:
```
115116 20:35:10.482414 --- SIGWINCH {si_signo=SIGWINCH, si_code=SI_KERNEL} ---
115338 20:35:16.328224 poll([{fd=7, events=POLLIN}], 1, 299999) = 1 ([{fd=7, revents=POLLIN}])
115338 20:35:16.328697 poll([{fd=7, events=POLLIN}], 1, 299999) = 1 ([{fd=7, revents=POLLIN}])
115338 20:35:16.329407 connect(13, {sa_family=AF_INET, sin_port=htons(8583), sin_addr=inet_addr("127.0.0.1")}, 16) = -1 EINPROGRESS (Operation now in progress)
115338 20:35:16.329870 poll([{fd=13, events=POLLOUT}], 1, -1) = 1 ([{fd=13, revents=POLLOUT}])
115338 20:35:16.330018 getsockopt(13, SOL_SOCKET, SO_ERROR, [0], [4]) = 0
115338 20:35:16.330280 poll([{fd=13, events=POLLOUT}], 1, 29999) = 1 ([{fd=13, revents=POLLOUT}])
115338 20:35:16.330575 poll([{fd=13, events=POLLIN}], 1, 29999 <unfinished ...>
115116 20:35:20.236144 --- SIGINT {si_signo=SIGINT, si_code=SI_KERNEL} ---
115338 20:35:20.236295 <... poll resumed> <unfinished ...>) = ?
115338 20:35:20.236790 +++ killed by SIGINT +++
```
One can infer from this that the process was stuck on polling the message until the timeout, so this pointed to the frame not being sent completely.
From there, I had a rough idea on where to look for in the gateway, so I moved to the code. After some debugging between the two test cases, I was able to find the issue and why the baseline worked and the other didn't. The issue was with the framing sent. The first test had a local decline path, so it was generating a new frame for the payload, but the second test forwarded a new frame after decoding, and that was where the issue was, as a small oversight caused the framing function to send two more bytes than expected to the upstream message, and this is why it kept waiting.
After all that, I fixed the issue, recompiled and ran the gateway again, testing both cases, having successful messages for logs and even logging the forwarding of the messages to upsteam.
```
[gateway] forwarded MTI=0800 elapsed_ms=1
```
Finally, I did one last regression test by running the gateway without the extended upstream timeout time, and it still forwarded messages as expected, showing the communication between authorizer and client.