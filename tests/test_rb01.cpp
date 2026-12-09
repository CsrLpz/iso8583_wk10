#include "rb01.hpp"
#include <iostream>
#include <string>

using namespace payment_gateway;

namespace
{
    int failures = 0;
    ParsedMessage make(const std::string& mti, bool has13, const std::string& de13, bool has14, const std::string& de14)
    {
        ParsedMessage m{};
        m.mti = mti;
        
        if (has13) { m.present[13] = true; m.fields[13] = de13; }
        if (has14) { m.present[14] = true; m.fields[14] = de14; }
        
        return m;
    }
    
    void check(const std::string& name, const std::string& got, const std::string& want)
    {
        if (got != want) { 
            ++failures; std::cerr << "FAIL " << name << ": expected '" << want << "' got '" << got << "'\n";
        } else {
            std::cout << "PASS " << name << "\n";
        }
    }
}

int main()
{
    const int Y = 2027;

    check("valid same month",        check_rb01(make("0200", true, "0315", true, "2703"), Y), "");
    check("valid last day",          check_rb01(make("0200", true, "0331", true, "2703"), Y), "");
    check("valid earlier month",     check_rb01(make("0200", true, "0110", true, "2703"), Y), "");
    check("valid future year",       check_rb01(make("0200", true, "0101", true, "2801"), Y), "");
    check("expired next month",      check_rb01(make("0200", true, "0401", true, "2703"), Y), "54");
    check("expired prev year",       check_rb01(make("0200", true, "0110", true, "2612"), Y), "54");
    check("expired Dec into Jan",    check_rb01(make("0200", true, "0101", true, "2612"), Y), "54");
    check("DE14 month 13",           check_rb01(make("0200", true, "0315", true, "2713"), Y), "30");
    check("DE14 month 00",           check_rb01(make("0200", true, "0315", true, "2700"), Y), "30");
    check("DE14 not four digits",    check_rb01(make("0200", true, "0315", true, "270"),  Y), "30");
    check("DE14 non-digit",          check_rb01(make("0200", true, "0315", true, "27X3"), Y), "30");
    check("DE13 April 31",           check_rb01(make("0200", true, "0431", true, "2703"), Y), "30");
    check("DE13 day 32",             check_rb01(make("0200", true, "0332", true, "2703"), Y), "30");
    check("DE13 month 13",           check_rb01(make("0200", true, "1315", true, "2703"), Y), "30");
    check("DE13 missing",            check_rb01(make("0200", false, "",    true, "2703"), Y), "30");
    check("Feb 29 leap year",        check_rb01(make("0200", true, "0229", true, "2802"), 2028), "");
    check("Feb 29 non-leap",         check_rb01(make("0200", true, "0229", true, "2702"), 2027), "30");
    check("no DE14 out of scope",    check_rb01(make("0200", true, "0315", false, ""),   Y), "");
    check("0100 in scope",           check_rb01(make("0100", true, "0401", true, "2703"), Y), "54");
    check("0200 in scope",           check_rb01(make("0200", true, "0401", true, "2703"), Y), "54");
    check("0210 response exempt",    check_rb01(make("0210", true, "0401", true, "2703"), Y), "");
    check("0220 advice exempt",      check_rb01(make("0220", true, "0401", true, "2703"), Y), "");
    check("0420 reversal exempt",    check_rb01(make("0420", true, "0401", true, "2703"), Y), "");
    check("0430 adv resp exempt",    check_rb01(make("0430", true, "0401", true, "2703"), Y), "");

    if (failures) { std::cerr << failures << " test(s) failed\n"; return 1; }
    
    std::cout << "All RB-01 tests passed\n";
    
    return 0;
}