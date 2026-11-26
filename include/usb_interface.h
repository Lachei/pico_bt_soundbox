#pragma once

#include <iostream>

#include "log_storage.h"
#include "settings.h"
#include "measurements.h"

// handle exactly one command from the input stream at a time (should be called in an endless loop)
static constexpr inline void handle_usb_command(std::istream &in = std::cin, std::ostream &out = std::cout) {
	const auto print_logs = [&out]{
		for (const auto& log: log_storage::Default().logs) {
			switch(log.severity) {
			case log_severity::Info   : out << "[Info   ]: "; break;
			case log_severity::Warning: out << "[Warning]: "; break;
			case log_severity::Error  : out << "[Error  ]: "; break;
			case log_severity::Fatal  : out << "[Fatal  ]: "; break;
			}
			out << log.message.sv() << '\n';
		}
	};

	std::string command;
	in >> command;
	if (command.empty() || command == "h" || command == "-h" || command == "--help" || command == "help") {
		out << "Device controlling the powerstages for a dc-dc converter\n";
		out << "The following commands are available to edit the state of the device:\n\n";
		out << "  h|-h|--help|help\n";
		out << "    Prints This help menu\n\n";
		out << "  status\n";
		out << "    Prints the status of the iot device, including measurement values, setting values, error state, wifi status\n\n";
		out << "  set ${variable} ${value}\n";
		out << "    Set the value of a variable. Available variables are:\n";
		out << "      Variable1\n";
		out << "      Variable2\n";
		out << "      Variable3\n\n";
		out << "  enable_wifi|ew\n";
		out << "    Activate wifi on the device\n\n";
		out << "  disable_wifi|dw\n";
		out << "    Disable wifi on the device\n\n";
		out << "  enable_ap|ea\n";
		out << "    Activate the acces point on the device (also activates wifi if disabled)\n\n";
		out << "  disable_ap|da\n";
		out << "    Disable the acces point on the device (leafs the other wifi untouched)\n\n";
		out << "  connect_wifi ${ssid} ${password}|cw\n";
		out << "    Store the wifi credentials for a certain ssid and connect if its available\n\n";
		out << "  set_log_level (info|warning|error|fatal)|sll\n";
		out << "    Set the log level to the specified value\n\n";;
		out << "  log|l\n";
		out << "    Print the log storage to the console\n\n";
		out << "  logs|ls\n";
		out << "    Print the log storage with a separator line to the console\n\n";
		out << "  s\n";
		out << "    Print a separator line with dashes\n\n";
	} else if (command == "status") {
		out << "measurements:\n";
		out << "-------------\n";
		out << measurements::Default();
		out << "settings:\n";
		out << "-------------\n";
		out << settings::Default();
	} else if (command == "set") {
		in >> settings::Default(); // sets fail bit on error
		if (!in)
			out << "Error at setting the value\n";
		in.clear();
	} else if (command == "enable_wifi" || command == "ew") {
		cyw43_arch_enable_sta_mode();
	} else if (command == "disable_wifi" || command == "dw") {
		cyw43_arch_disable_sta_mode();
	} else if (command == "set_log_level" || command == "sll") {
		std::string level;
		in >> level;
		if      (level == "info") log_storage::Default().cur_severity = log_severity::Info;
		else if (level == "warning") log_storage::Default().cur_severity = log_severity::Warning;
		else if (level == "error") log_storage::Default().cur_severity = log_severity::Error;
		else if (level == "fatal") log_storage::Default().cur_severity = log_severity::Fatal;
		else out << "[ERROR] severity " << level << " not allowed. Allowed values are: info|warning|error|fatal\n";
	} else if (command == "log" || command == "l") {
		print_logs();
	} else if (command == "logs" || command == "ls") {
		out << "--------------------------------------\n";
		print_logs();
	} else if (command == "s") {
		out << "--------------------------------------\n";
	} else {
		out << "[ERROR] Command " << command << " unknown. Run command 'help' for a list of all available commands\n";
	}
}

