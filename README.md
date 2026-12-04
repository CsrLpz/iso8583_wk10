## Day 5 Written Questions

**1. Why can a gateway reject a request locally while an upstream authorization remains necessary for allowed requests?**
The gateway only has local infrastructure data (like a list of allowed merchants or basic format checks). It does not have access to the customer's bank account balance or risk profile. Therefore, it can reject obvious errors locally to save network resources, but it must forward allowed requests to the upstream authorizer (the bank) for the final financial approval.

**2. Explain how backpressure differs from a transaction policy check.**
Backpressure is a system-level protection mechanism that slows down or rejects traffic when the gateway is overloaded (e.g., CPU or memory is maxed out). A policy check is a business-level decision based on the content of the message (e.g., the amount is too high). Backpressure protects the infrastructure; policy protects the business.

**3. Why should policy evaluation return an explicit result and reason instead of mixing database writes into every rule?**
Separating the decision from the side effects (like database writes) makes the rules pure, predictable, and easy to unit test. If a rule fails, it just returns a reason. The central system can then handle the database write once, ensuring data consistency and making it easier to audit why a specific decision was made.

**4. What is the risk of treating an SQL lookup failure as “merchant not registered”?**
If the database is locked or offline, treating it as "merchant not registered" masks a technical outage as a business decline. This would wrongly decline all transactions during an outage and record false reasons in the audit logs. A technical failure should return a system error (or fail-open/closed based on policy), never a specific business decline.

**5. Why is a monotonic clock preferable to wall-clock time when measuring gateway latency?**
A wall-clock (`system_clock`) can be adjusted by network time synchronization (NTP) or manual changes, causing time to jump forward or backward. A monotonic clock (`steady_clock`) is guaranteed to only move forward at a constant rate, so measuring the difference between two readings gives an accurate elapsed time without jumping.