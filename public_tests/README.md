# Day 5 public gateway tests

Run these tests from the package's `student/` directory.
The script reuses the Python standard-library network/SQLite fixture in
`day05_codec_only/tests/public/test_persistence.py`.

Build your gateway and run:

    python3 public_tests/test_day05_gateway.py \
      --gateway ./day05_codec_only/build/gateway

Run one scenario with `--case amount`, `--case luhn`, `--case merchant`,
`--case allowed`, `--case fragments`, `--case precedence`, `--case missing`,
or `--case bad_bitmap`.

The tests create temporary databases and loopback sockets. They do not
modify a student's existing transactions database.

## Questions
1. Why can a gateway reject a request locally while an upstream authorization remains necessary for allowed requests?
A: Because the gateway has to validate the input, and if there is invalid input, such has an invalid PAN or an unmet business rule, the request should be rejected locally, to save the authorizer from having to process invalid requests. However, the gateway is NOT the authorizer, so it still needs to forward the valid requests to the authorizer and send back the decision to the client.
2. Explain how backpressure differs from a transaction policy check.
A: Because backpressure is the protection of the system against work that comes up faster than it can be processed. This means that it is about resources, not about business rules.
3. Why should policy evaluation return an explicit result and reason instead of mixing database writes into every rule?
A: Because this avoids duplicate writes, unclear ordering and hidden dependencies. This makes every decision auditable.
4. What is the risk of treating an SQL lookup failure as “merchant not registered”?
A: Because it hides an outage, creating a wrong record for a transaction and difficulting any investigation into what could be wrong.
5. Why is a monotonic clock preferable to wall-clock time when measuring gateway latency?
A: Because monotonic clocks always go forward, being precise, meanwhile a wall clock can be adjusted at any time during the program execution, which can cause jumps in the time, or even negative time.
