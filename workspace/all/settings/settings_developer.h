#ifndef SETTINGS_DEVELOPER_H
#define SETTINGS_DEVELOPER_H

#include "ui_settings_menu.h"

// Create and return the Developer settings page; ssh_no_password: root logs in without one (ssh_desc.h)
SettingsPage* developer_page_create(int ssh_no_password);

// Destroy the Developer settings page
void developer_page_destroy(SettingsPage* page);

#endif // SETTINGS_DEVELOPER_H
