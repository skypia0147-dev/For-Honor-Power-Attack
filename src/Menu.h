#pragma once

// The settings page in SKSE Menu Framework (Nexus 120352), when that mod is
// installed. Optional: the functions its DLL exports are called by name, so
// nothing of it is needed to build or to run.
namespace FHPA::Menu
{
	void Register();  // kDataLoaded, after Config::Load
}
