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

1. What is SQL injection? Explain the difference between the SQL statement and its bound parameter values, and why parameterized queries protect against this vulnerability.
SQL injection is an attack where a user inputs malicious SQL code into a form field, tricking the database into executing it as part of the query. The SQL statement is the pre-compiled structure (e.g., SELECT * FROM users WHERE id = ?), while the parameter is the raw data bound to it. Parameterized queries treat the bound data strictly as values, never as executable code, which neutralizes the attack.

2. Explain the purpose of a primary key and a foreign key in a relational database. Give an example of how each could be used in a transaction-processing system.
A primary key uniquely identifies every row in a table (e.g., transaction_id in a transactions table). A foreign key links a row in one table to a row in another, enforcing referential integrity. For example, a transactions table could have a terminal_id foreign key that references the terminals table, ensuring every transaction is tied to a valid terminal.

3. A transaction requires two related database updates, but the second one fails. Explain atomicity and how COMMIT and ROLLBACK preserve a consistent result.
Atomicity guarantees that a transaction is "all or nothing." If the second update fails, the entire transaction must be aborted. The COMMIT command saves all changes permanently, while ROLLBACK undoes any changes made since the transaction began, ensuring the database never ends up in a half-finished, inconsistent state.

4. Two database clients read the same record and both attempt to update it. What is a lost update? Explain one database-level method of preventing it.
A lost update occurs when two clients read the same data, and one client's update overwrites the other's, losing the first change. A database-level method to prevent this is using optimistic concurrency control (like a version number column) or pessimistic locking (using SELECT ... FOR UPDATE to lock the row while the first client edits it).

5. A database contains millions of transaction records. Explain how an index can speed up searches by a transaction reference and date, and identify one cost of maintaining indexes.
An index acts like a book's table of contents, allowing the database to jump directly to the matching rows rather than scanning the entire table (a full table scan). The cost is that indexes take up extra disk space and slow down INSERT, UPDATE, and DELETE operations, because the index must be updated every time the data changes.