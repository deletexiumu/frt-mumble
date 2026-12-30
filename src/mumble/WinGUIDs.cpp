// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <functiondiscoverykeys.h>
// initguid.h defines the macro INITGUID before including guiddef.h
// which causes DEFINE_GUID to actually set the value of that GUID
// (instead of only declaring its name as an extern variable).
#include <initguid.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propkey.h>
#include <strsafe.h>
#include <wtypes.h>
#ifdef _INC_FUNCTIONDISCOVERYKEYS
#	undef _INC_FUNCTIONDISCOVERYKEYS
#endif
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propidl.h>
