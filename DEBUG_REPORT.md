## Initial observable symptom and reproduction
### Symptom
The gateway is rejecting authorization requests correctly without forwarding them to the upstream authorizer. The client does receive a proper decline answer, but the transaction is not updated in the database, still showing as "PENDING".

### Reproduction steps
Run the test acceptance script with the following arguments:
```
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
```

## Most useful GDB commands and observed evidence
First, our entrypoint command was at the start of the session, as it can be inferred that there is a connection, so the problem is during the processing, so the following command is used to start
```
break payment_gateway::Session::start
```
From there, I moved through the execution, checking every function once by using 
```
step
```
 just to verify. However, it can be inferred that this is a recording issue in the database rather than a problem with the received message. I placed my next break in
```
break payment_gateway::Session::record_transaction
```
as this was where the issue was most probable to be. I executed it first and found no issue by inspecting the parameters and variables with
```
print
```
finding no issue. However, I noticed that there was a second function call, and by using
```
backtrace
```
and inspecting the parameters I was able to find the mismatch, where the direction parameter had a bad hardcoded parameter passed.



## Root cause and reasoning
The root cause is that the record_transaction function has a wrong hardcoded value, treating a response transaction as a request, so it follows the wrong execution flow for that transaction. The proposed fix is to update this value, changing it to match with the response payload it is expecting. Proposed future changes to avoid this involve using an enum instead of a hardcoded string (Not implemented in this case).

## Final test results
By running the tests after the fix, I had the following results:
```
Internal ctest changing into directory: /workspace/build
Test project /workspace/build
    Start 1: parser_complete
1/1 Test #1: parser_complete ..................   Passed    0.00 sec

100% tests passed, 0 tests failed out of 1
```
and
```
root@e7db74d1ee65:/workspace# python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
PASS local: ISO responses, routing and persistence
```