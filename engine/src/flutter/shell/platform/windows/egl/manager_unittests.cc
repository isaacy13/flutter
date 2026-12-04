// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/windows/egl/manager.h"

#include <d3d10.h>

#include <memory>
#include <set>
#include <vector>

#include "gtest/gtest.h"

namespace flutter {
namespace testing {

namespace {

// Whether ANGLE can create an OpenGL ES context of |client_version| on
// |manager|'s display.
bool CanCreateGLESContext(const egl::Manager& manager, EGLint client_version) {
  const EGLint attributes[] = {EGL_CONTEXT_CLIENT_VERSION, client_version,
                               EGL_NONE};
  EGLContext context = ::eglCreateContext(
      manager.egl_display(), manager.egl_config(), EGL_NO_CONTEXT, attributes);
  if (context == EGL_NO_CONTEXT) {
    ::eglGetError();  // Clear the error.
    return false;
  }
  ::eglDestroyContext(manager.egl_display(), context);
  return true;
}

}  // namespace

TEST(EGLManagerTest, FeatureLevel10CapLimitsToOpenGLES2) {
  // Create an uncapped manager first to verify this machine supports OpenGL ES
  // 3.0; otherwise the cap has nothing to limit and the test proves nothing.
  auto uncapped = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                       /*allow_inverted_surface=*/false);
  ASSERT_NE(uncapped, nullptr);
  if (!CanCreateGLESContext(*uncapped, 3)) {
    GTEST_SKIP() << "This machine only supports OpenGL ES 2.0.";
  }

  auto capped = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                     /*allow_inverted_surface=*/false,
                                     egl::D3DFeatureLevel{10, 0});
  ASSERT_NE(capped, nullptr);
  EXPECT_TRUE(CanCreateGLESContext(*capped, 2));
  EXPECT_FALSE(CanCreateGLESContext(*capped, 3));
}

// Regression test for https://github.com/flutter/flutter/issues/196618
TEST(EGLManagerTest, EnablesMultithreadProtection) {
  auto manager = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                      /*allow_inverted_surface=*/false);
  ASSERT_NE(manager, nullptr);

  Microsoft::WRL::ComPtr<ID3D11Device> device;
  ASSERT_TRUE(manager->GetDevice(&device));
  ASSERT_NE(device, nullptr);

  Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
  device->GetImmediateContext(&device_context);
  ASSERT_NE(device_context, nullptr);

  Microsoft::WRL::ComPtr<ID3D10Multithread> multithread;
  ASSERT_TRUE(SUCCEEDED(device_context.As(&multithread)));
  EXPECT_TRUE(multithread->GetMultithreadProtected());
}

// Engines must not share a display: ANGLE doesn't guard the state of a
// display's Direct3D device across contexts.
// See: https://github.com/flutter/flutter/issues/197347
TEST(EGLManagerTest, ManagersHaveDisplaysOfTheirOwn) {
  auto first = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                    /*allow_inverted_surface=*/false);
  auto second = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                     /*allow_inverted_surface=*/false);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NE(first->egl_display(), second->egl_display());

  {
    Microsoft::WRL::ComPtr<ID3D11Device> first_device;
    Microsoft::WRL::ComPtr<ID3D11Device> second_device;
    ASSERT_TRUE(first->GetDevice(first_device.GetAddressOf()));
    ASSERT_TRUE(second->GetDevice(second_device.GetAddressOf()));
    EXPECT_NE(first_device.Get(), second_device.Get());
  }

  // Destroying a manager leaves the others' displays alone.
  first.reset();
  EXPECT_TRUE(CanCreateGLESContext(*second, 2));
}

// A feature level cap is part of what tells displays apart, and must not make
// one manager's key look like another's.
TEST(EGLManagerTest, CappedManagersHaveDisplaysOfTheirOwn) {
  std::vector<std::unique_ptr<egl::Manager>> managers;
  // Enough managers to use up the keys earlier tests returned, so that
  // consecutive keys are taken with and without a cap.
  for (int i = 0; i < 4; i++) {
    managers.push_back(egl::Manager::Create(egl::GpuPreference::NoPreference,
                                            /*allow_inverted_surface=*/false,
                                            egl::D3DFeatureLevel{10, 0}));
    managers.push_back(egl::Manager::Create(egl::GpuPreference::NoPreference,
                                            /*allow_inverted_surface=*/false));
  }

  std::set<EGLDisplay> displays;
  for (const auto& manager : managers) {
    ASSERT_NE(manager, nullptr);
    displays.insert(manager->egl_display());
  }
  EXPECT_EQ(displays.size(), managers.size());
}

TEST(EGLManagerTest, DestroyingAManagerTerminatesItsDisplay) {
  auto manager = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                      /*allow_inverted_surface=*/false);
  ASSERT_NE(manager, nullptr);
  const EGLDisplay display = manager->egl_display();
  ASSERT_NE(::eglQueryString(display, EGL_VERSION), nullptr);

  manager.reset();

  // A terminated display answers no queries.
  EXPECT_EQ(::eglQueryString(display, EGL_VERSION), nullptr);
  ::eglGetError();  // Clear the error.
}

// ANGLE never frees a display, so managers must not leave a new one behind
// each time an engine starts and stops.
TEST(EGLManagerTest, DisplaysAreReused) {
  auto manager = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                      /*allow_inverted_surface=*/false);
  ASSERT_NE(manager, nullptr);
  const EGLDisplay display = manager->egl_display();
  manager.reset();

  for (int i = 0; i < 3; i++) {
    manager = egl::Manager::Create(egl::GpuPreference::NoPreference,
                                   /*allow_inverted_surface=*/false);
    ASSERT_NE(manager, nullptr);
    EXPECT_EQ(manager->egl_display(), display);
    EXPECT_TRUE(CanCreateGLESContext(*manager, 2));
    manager.reset();
  }
}

}  // namespace testing
}  // namespace flutter
