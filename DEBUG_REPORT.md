# DEBUG_REPORT — Local decline not persisted

## 1. Initial symptom and reproduction
Running the local acceptance test failed with an SQLite mismatch:
expected=[('005001','DECLINED','61'), ('005002','DECLINED','14'), ('005003','DECLINED','03')]
actual  =[('005001','PENDING',None), ('005002','PENDING',None), ('005003','PENDING',None)]

The ISO decline responses were correct, but the database rows remained PENDING.

Reproduction command:
    python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local

<!-- ![Initial Failure](failure.png) -->

## 2. GDB Commands and Observed Evidence
I built the gateway with `-DCMAKE_BUILD_TYPE=Debug` and used GDB to investigate.
Command: `break payment_gateway::Session::record_transaction`

**First Stop (Request):**
(gdb) backtrace
#0  payment_gateway::Session::record_transaction (msg=..., direction="request") at session.cpp:55
#1  payment_gateway::Session::start (...) at session.cpp:302
302                         record_transaction(request,"request");

**Second Stop (Decline Response):**
(gdb) continue
Thread 2 hit Breakpoint 2, payment_gateway::Session::record_transaction (msg=..., direction="response") at session.cpp:55
(gdb) print msg.mti
$1 = "0110"
(gdb) print msg.fields[39]
$3 = "61"

<!-- ![GDB First Stop](gdb1.png) -->
<!-- ![GDB Second Stop](gdb2.png) -->

## 3. Root Cause and Correction
The local decline path was saving the gateway's own decline response incorrectly.

When the gateway creates a local decline, it calls `record_transaction(request, "request")` first to insert the row as `PENDING`. Immediately after, it calls `record_transaction(response, "request")` to save the decline. 

However, the `record_transaction` function looks at that second argument to decide what to do. If it sees `"request"`, it runs an `INSERT` statement and marks the row as `PENDING`. It only runs the `UPDATE` statement (to set the status to `DECLINED` and save the response code) if the argument is `"response"`.

Because the local decline path passed `"request"` instead of `"response"`, the gateway kept trying to insert the decline as a brand new pending transaction, instead of updating the existing one.

**The fix:** I changed line 303 in `session.cpp` from `record_transaction(response,"request");` to `record_transaction(response,"response");`. This ensures the function triggers the update logic, correctly setting the transaction status to `DECLINED` and saving the `outcome_code` (like `61`, `14`, or `03`).

## 4. Final Test Results
After the fix, I rebuilt and ran the tests:
- `ctest`: 1/1 passed
- `--scenario normal`: PASS normal
- `--scenario local`: PASS local

<!-- ![Final Test Results](final_tests.png) -->

---

# Part A: Five Questions

**1. Symptoms and causes.** Explain the difference between a symptom and a root cause. Why should a developer reproduce a defect before changing the code?
A symptom is the observable failure, what you can see from outside, like a test failing or a database row in the wrong state. A root cause is the mechanism inside the code that produces that failure. You reproduce the defect first so you have a baseline (you know exactly what "broken" looks like), a check on your assumptions, and a before/after you can compare after your fix. Without reproduction you cannot prove your change actually fixed anything.

**2. Debug builds.** What do the compiler options -g and -O0 do? Why can aggressive optimization complicate a GDB investigation?
-g includes debug information in the binary. -O0 turns off optimization, so the compiled program follows the source closely. Aggressive optimization (-O2/-O3) can inline functions (so your breakpoint no longer exists), reorder operations, and keep variables only in registers, GDB then reports them as <optimized out>. The program is still correct; it is just much harder to inspect.

**3. Execution control.** Compare the GDB commands step, next, and finish. Give a situation in which each command is useful.
‘next’ runs the current line and stops at the next one; if the line calls a function, the whole function runs without stopping inside it. Useful for stepping over code you already trust. step does the same but enters the called function and stops at its first line, useful when you suspect a helper. ‘finish’ runs until the current function returns and shows the return value, useful when you only care what a function gives back.

**4. Breakpoints and watchpoints.** Explain the difference between a breakpoint and a watchpoint. When would a watchpoint be preferable to repeatedly inspecting a variable?
A breakpoint stops the program when execution reaches a specific line or function, answering "what happens when we get here?" A watchpoint stops the program when a variable or memory location changes, answering "who changed this value?" A watchpoint is better when a value changes unexpectedly and you don't know which code changes it, instead of stopping at many places and printing the variable repeatedly, GDB tells you the exact moment it changes.

**5. Following the call stack.** A function produces an unexpected return value. Describe how you would use break, run, backtrace, frame, and print to investigate it without guessing at a fix.
Set a breakpoint in the function that returns the unexpected value with ‘break funcname’, then ‘run’. When it stops, use ‘backtrace’ to see the call stack and how the function was reached, and ‘frame N’ to move to the caller and inspect its arguments with ‘info args’ and locals with ‘info locals’. Use ‘print’ to inspect the actual value at each step, and compare it with what you expected. Then ‘finish’ to see the returned value. Working backward from the wrong result to where the wrong input came from avoids guessing at a fix.