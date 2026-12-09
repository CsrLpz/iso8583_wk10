#pragma once
#include "iso8583_parser.hpp"
#include <string>

namespace payment_gateway
{
    std::string check_rb01(const ParsedMessage& request, int receipt_year);
    bool is_real_date(int year, int month, int day);
    int two_digit_year_to_full(int yy);
}