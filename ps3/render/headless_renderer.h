/*
 * PS3-STUB: headless renderer module for xrEngine bring-up.
 *
 * Implements the RendererModule contract plus a no-op IRender / IRenderFactory
 * pair so a test can exercise CEngineAPI's renderer list, SetupEnv, window
 * flags and device create/destroy calls without an RSX renderer yet. It does
 * not draw anything or create an RSX context.
 */
#pragma once

class RendererModule;

RendererModule* GetPs3HeadlessRendererModule();
