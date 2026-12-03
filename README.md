# ISO 8583 - Week 10 Day 4 - Student starter

This is the **complete Day 3 TCP gateway and 57-DE NIBSS parser**, extended with an
**unfinished Day 4 SQLite RAII wrapper**. You must implement the wrapper and use it
to persist financial operations. The TCP gateway remains a transparent proxy;
it must not fabricate responses, apply merchant authorization rules, or change
forwarded data. See `../worksheet/DAY04_START_HERE.md` and the PDF worksheet
in that same directory.

## What's provided

- Fully working `gateway`, `session`, `logger`, `iso8583_parser` modules
- `include/database.hpp`, `src/database.cpp` with method bodies marked TODO
- `schema.sql` plus `tools/init_database.py` to provision a test database
- Public TCP and persistence acceptance suites
- Worksheet with general SQL questions and an SQLite C API quick reference

## Start

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2
ctest --test-dir build --output-on-failure
python3 tools/init_database.py --db /tmp/day04.sqlite --reset
ISO8583_DB_PATH=/tmp/day04.sqlite ./build/gateway 127.0.0.1:8500 127.0.0.1:8501
```

Run the existing gateway regression:

```sh
python3 tests/test_gateway_integration.py --gateway ./build/gateway
```

Run the **Day 4** acceptance suite once you have implemented persistence:

```sh
python3 tests/public/test_persistence.py --gateway ./build/gateway
```

**Expected starter condition:** build and Day 3 tests pass; the Day 4 tests **fail**
until the SQLite wrapper and gateway persistence integration are implemented.

## Operating constraints

Each worker must use a separate SQLite connection to the same database file
selected via `ISO8583_DB_PATH`. Keep binding placeholders named (`:stan`, `:rrn`,
`:day`); positional bind arguments must use per-statement constants, not magic
numeric literals. Use the schema and correlation contract specified in the PDF.

All testing uses synthetic data. Never persist raw ISO messages or full PAN,
Track 2, PIN blocks or DE55 contents.

## SQL and relational database questions
1. What is SQL injection? Explain the difference between the SQL statement and its bound parameter values, and why parameterized queries protect against this vulnerability.
A: SQL injection is a malicious attack where a third party inputs SQL queries through user input in order to manipulate the database. 
An SQL statement defines the structure of the operations of a query, and the bound parameters provide the data for the query. Parametrized queries ensure that the input is treated as data, instead of an SQL query.
2. Explain the purpose of a primary key and a foreign key in a relational database. Give an example of how each could be used in a transaction-processing system.
A: A private key is an unique identifier for every record in a table, ensuring there are no duplicate records for the same identifier. A foreign key is a reference for a primary key in another table, with the purpose of establishing a relationship between records in different tables.
3. A transaction requires two related database updates, but the second one fails. Explain atomicity and how COMMIT and ROLLBACK preserve a consistent result.
A: Atomicity means that a transaction must be completed in its entirety, or not executed at all. To achieve this, COMMIT permanently applies all changes after all operations are successful, and ROLLBACK reverses the changes of all the operations after one fails.
4. Two database clients read the same record and both attempt to update it. What is a lost update? Explain one database-level method of preventing it.
A:  A lost update is when two clients try to write at the same time at a record, the first one writes and saves, only for the second one to write and save, silently overwriting the first transaction. One way to porevent this is by locking, assuring that only one writer can work on one row at a time, for example using BEGIN IMMEDIATE, which applies a write lock until the changes are commited.
5. A database contains millions of transaction records. Explain how an index can speed up searches by a transaction reference and date, and identify one cost of maintaining indexes.
A: An index is a structure that helps the database to locate records faster without having to scan every row in a table. However, there are costs to using indexes, such as requiring additional storage space, and having the need to be updated whenever an operation occurs on a record, which can make writes slower.