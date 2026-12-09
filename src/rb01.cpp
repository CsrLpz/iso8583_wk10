#include "rb01.hpp"

namespace payment_gateway
{
    int two_digit_year_to_full(int yy) { return 2000 + yy; }

    bool is_real_date(int year, int month, int day)
    {
        if (month < 1 || month > 12) return false;
        if (day < 1) return false;
        
        static const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
        int max_day = days[month - 1];
        
        if (month == 2) {
            const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
            if (leap) max_day = 29;
        }
        
        return day <= max_day;
    }

    std::string check_rb01(const ParsedMessage& request, int receipt_year)
    {
        if (request.mti.size() != 4) return "";
        
        const char cls  = request.mti[1];
        const char func = request.mti[2];
        
        if (func != '0') return "";
        if (cls != '1' && cls != '2') return "";
        if (!request.present[14]) return "";

        const std::string& de14 = request.fields[14];
        
        if (de14.size() != 4) return "30";
        
        for (char c : de14) if (c < '0' || c > '9') return "30";
        
        const int exp_yy = (de14[0]-'0')*10 + (de14[1]-'0');
        const int exp_mm = (de14[2]-'0')*10 + (de14[3]-'0');
        
        if (exp_mm < 1 || exp_mm > 12) return "30";

        if (!request.present[13]) return "30";
        
        const std::string& de13 = request.fields[13];
        
        if (de13.size() != 4) return "30";
        
        for (char c : de13) if (c < '0' || c > '9') return "30";
        
        const int tx_mm = (de13[0]-'0')*10 + (de13[1]-'0');
        const int tx_dd = (de13[2]-'0')*10 + (de13[3]-'0');
        
        if (!is_real_date(receipt_year, tx_mm, tx_dd)) return "30";

        const int exp_year = two_digit_year_to_full(exp_yy);
        
        if (receipt_year > exp_year) return "54";
        if (receipt_year == exp_year && tx_mm > exp_mm) return "54";
        
        return "";
    }
}