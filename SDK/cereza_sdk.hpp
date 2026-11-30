#pragma once

// cereza_sdk.hpp — Header Raiz Unificado do CerezaPC Mini-SDK (C++20)
//
// Filosofia de Orquestra:
// - Headers Publicos Puros: Apenas structs POD, assinaturas de funcoes livres
//   sob namespace cereza::sdk e constantes publicas (teto de 120 linhas).
// - Ocultacao de Guest: Nenhum detalhe de offset ou memoria guest vaza aqui.
// - Implementacao encapsulada em src/sdk (teto de 300 linhas).

#include "core/types.hpp"
#include "core/memory.hpp"
#include "core/runtime.hpp"
#include "core/probe.hpp"
#include "core/time.hpp"
#include "core/log.hpp"

#include "gameplay/cereza.hpp"
#include "gameplay/cheshire.hpp"
#include "gameplay/camera.hpp"
#include "gameplay/input.hpp"
#include "gameplay/world.hpp"
#include "gameplay/state.hpp"

#include "graphics/render.hpp"
#include "graphics/model_lod.hpp"
#include "storage/saves.hpp"
