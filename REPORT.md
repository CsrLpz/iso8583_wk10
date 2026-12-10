# REPORT — Merchant transaction permissions (RB-01 Day 4)

## Requirement
Registered merchants may only perform transaction types listed in
merchant_permissions. For MTIs 0100 and 0200, the gateway computes
transaction_type = MTI + first 2 chars of DE3, looks it up in the database,
and rejects locally with DE39=58 if no row exists. Rejected requests are
never forwarded. Existing behavior (unregistered merchant = 03, advice/reversal
exempt, all prior rules) is preserved.

## Implementation
Modified `decision()` in `src/session.cpp`:
1. Existing merchant registration check runs first (unchanged, DE39=03).
2. For MTIs 0100 and 0200 only, prepared statement:
   SELECT 1 FROM merchant_permissions
   WHERE merchant_ref=:merchant AND transaction_type=:tx
   → no row means return "58".
3. Database failure returns "96" (technical error, never treated as a decline).
All values bound as parameters. No merchant IDs hardcoded in C++.

## Evidence
All requests sent with tools/lab_peer.py client, authorizer on port 8501,
gateway on port 8500. Database: payments.sqlite.

|          Scenario           |                Request                | Client DE39 | Authorizer received? |
|-----------------------------|---------------------------------------|-------------|----------------------|
| Permitted purchase          | 0200/00, MERCHANT0000001, STAN 000101 |      00     |          yes         |
| Refund without permission   | 0200/20, MERCHANT0000003, STAN 000102 |      58     |          no          |
| Permitted pre-auth          | 0100/60, MERCHANT0000004, STAN 000103 |      00     |          yes         |
| Live change (delete 02004F) | 0200/4F, MERCHANT0000001, STAN 000104 |      58     |          no          |
| Live change restored        | 0200/4F, MERCHANT0000001, STAN 000105 |      00     |          yes         |
| Unregistered merchant       | 0200/00, MERCHANT9999999, STAN 000106 |      03     |          no          |
| Exempt MTI (reversal)       | 0420/00, MERCHANT0000003, STAN 000107 |      00     |          yes         |

The live-change scenario (STAN 000104 → 58, then 000105 → 00) demonstrates
that a permission update takes effect immediately without recompiling.

## Regression
- CTest: 1/1 passed (parser_complete).
- Unregistered merchant still returns 03 (STAN 000106).
- Reversal (0420) forwarded normally (STAN 000107), unaffected by the
  permission check.

## Schema
No schema change. merchant_permissions was already supplied in schema.sql
with CREATE TABLE IF NOT EXISTS and INSERT OR IGNORE, so existing data is
preserved when the script is rerun.

## No existing defects observed
No unrelated defects were found during this exercise.