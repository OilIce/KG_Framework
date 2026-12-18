#pragma once
#include "Window.h"
#include "ObjLoader.h"

void CheckHR(HRESULT result, const char* operation) {
  if (FAILED(result)) {
    std::ostringstream message;
    message << operation << " failed. HRESULT = 0x" << std::hex
            << static_cast<unsigned long>(result);
    throw std::runtime_error(message.str());
  }
}

class D3D12Renderer {
 public:
  static constexpr UINT FrameCount = 2;

  struct Vertex {
    XMFLOAT3 Position;
    XMFLOAT3 Normal;
  };

  struct alignas(16) SceneConstants {
    XMFLOAT4X4 WorldViewProjection;
    XMFLOAT4X4 World;
    XMFLOAT4 LightDirection;
    XMFLOAT4 LightColor;
    XMFLOAT4 AmbientColor;
    XMFLOAT4 CameraPosition;
    XMFLOAT4 MaterialColor;
  };

  ~D3D12Renderer() {
    if (m_commandQueue && m_fence && m_fenceEvent) {
      try {
        WaitForGpu();
      } catch (...) {
      }
    }

    if (m_constantBuffer && m_mappedConstants)
      m_constantBuffer->Unmap(0, nullptr);

    if (m_fenceEvent) CloseHandle(m_fenceEvent);
  }

  void Initialize(HWND hwnd, UINT width, UINT height) {
    m_width = width;
    m_height = height;

    UINT factoryFlags = 0;

#if defined(_DEBUG)
    ComPtr<ID3D12Debug> debugController;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController)))) {
      debugController->EnableDebugLayer();
      factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
    }
#endif

    ComPtr<IDXGIFactory4> factory;
    CheckHR(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&factory)),
            "CreateDXGIFactory2");

    HRESULT deviceResult = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0,
                                             IID_PPV_ARGS(&m_device));

    if (FAILED(deviceResult)) {
      ComPtr<IDXGIAdapter> warpAdapter;
      CheckHR(factory->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter)),
              "EnumWarpAdapter");

      CheckHR(D3D12CreateDevice(warpAdapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                IID_PPV_ARGS(&m_device)),
              "D3D12CreateDevice(WARP)");
    }

    CreateCommandQueue();
    CreateSwapChain(factory.Get(), hwnd, width, height);
    CreateRenderTargets();
    CreateDepthStencil();
    CreateCommandObjects();
    CreateSynchronizationObjects();
    CreateRootSignature();
    CreatePipelineState();
    CreateGeometry();
    CreateConstantBuffer();
    CreateViewport(width, height);
  }

  void Render(const FLOAT clearColor[4], double totalTime) {
    UpdateConstantBuffer(totalTime);

    CheckHR(m_commandAllocator->Reset(), "CommandAllocator::Reset");
    CheckHR(
        m_commandList->Reset(m_commandAllocator.Get(), m_pipelineState.Get()),
        "CommandList::Reset");

    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    m_commandList->RSSetViewports(1, &m_viewport);
    m_commandList->RSSetScissorRects(1, &m_scissorRect);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_renderTargets[m_frameIndex].Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    m_commandList->ResourceBarrier(1, &barrier);

    D3D12_CPU_DESCRIPTOR_HANDLE renderTarget =
        m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    renderTarget.ptr += static_cast<SIZE_T>(m_frameIndex) * m_rtvDescriptorSize;

    m_commandList->OMSetRenderTargets(1, &renderTarget, FALSE, &m_dsvHandle);
    m_commandList->ClearRenderTargetView(renderTarget, clearColor, 0, nullptr);
    m_commandList->ClearDepthStencilView(m_dsvHandle, D3D12_CLEAR_FLAG_DEPTH,
                                         1.0f, 0, 0, nullptr);

    m_commandList->SetPipelineState(m_pipelineState.Get());
    m_commandList->SetGraphicsRootConstantBufferView(
        0, m_constantBuffer->GetGPUVirtualAddress());

    m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_commandList->IASetVertexBuffers(0, 1, &m_vertexBufferView);
    m_commandList->IASetIndexBuffer(&m_indexBufferView);

    m_commandList->DrawIndexedInstanced(m_indexCount, 1, 0, 0, 0);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    m_commandList->ResourceBarrier(1, &barrier);

    CheckHR(m_commandList->Close(), "CommandList::Close");

    ID3D12CommandList* commandLists[] = {m_commandList.Get()};
    m_commandQueue->ExecuteCommandLists(1, commandLists);

    CheckHR(m_swapChain->Present(1, 0), "SwapChain::Present");

    WaitForGpu();
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
  }

  void WaitForGpu() {
    if (!m_commandQueue || !m_fence || !m_fenceEvent) return;

    const UINT64 valueToWaitFor = m_fenceValue++;
    CheckHR(m_commandQueue->Signal(m_fence.Get(), valueToWaitFor),
            "CommandQueue::Signal");

    if (m_fence->GetCompletedValue() < valueToWaitFor) {
      CheckHR(m_fence->SetEventOnCompletion(valueToWaitFor, m_fenceEvent),
              "Fence::SetEventOnCompletion");

      const DWORD waitResult = WaitForSingleObject(m_fenceEvent, INFINITE);

      if (waitResult != WAIT_OBJECT_0)
        throw std::runtime_error("Waiting for the GPU failed.");
    }
  }

 private:
  static constexpr UINT IndexCount = 36;
  static constexpr UINT ConstantBufferAlignment = 256;

  void CreateCommandQueue() {
    D3D12_COMMAND_QUEUE_DESC queueDescription{};
    queueDescription.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDescription.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    queueDescription.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

    CheckHR(m_device->CreateCommandQueue(&queueDescription,
                                         IID_PPV_ARGS(&m_commandQueue)),
            "CreateCommandQueue");
  }

  void CreateSwapChain(IDXGIFactory4* factory, HWND hwnd, UINT width,
                       UINT height) {
    DXGI_SWAP_CHAIN_DESC1 swapChainDescription{};
    swapChainDescription.Width = width;
    swapChainDescription.Height = height;
    swapChainDescription.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDescription.SampleDesc.Count = 1;
    swapChainDescription.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDescription.BufferCount = FrameCount;
    swapChainDescription.Scaling = DXGI_SCALING_STRETCH;
    swapChainDescription.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swapChainDescription.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;

    ComPtr<IDXGISwapChain1> swapChain;
    CheckHR(factory->CreateSwapChainForHwnd(m_commandQueue.Get(), hwnd,
                                            &swapChainDescription, nullptr,
                                            nullptr, &swapChain),
            "CreateSwapChainForHwnd");

    CheckHR(swapChain.As(&m_swapChain), "Query IDXGISwapChain3");
    CheckHR(factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER),
            "MakeWindowAssociation");

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
  }

  void CreateRenderTargets() {
    D3D12_DESCRIPTOR_HEAP_DESC heapDescription{};
    heapDescription.NumDescriptors = FrameCount;
    heapDescription.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heapDescription.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    CheckHR(m_device->CreateDescriptorHeap(&heapDescription,
                                           IID_PPV_ARGS(&m_rtvHeap)),
            "CreateDescriptorHeap(RTV)");

    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_CPU_DESCRIPTOR_HANDLE handle =
        m_rtvHeap->GetCPUDescriptorHandleForHeapStart();

    for (UINT i = 0; i < FrameCount; ++i) {
      CheckHR(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])),
              "SwapChain::GetBuffer");

      m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr,
                                       handle);

      handle.ptr += m_rtvDescriptorSize;
    }
  }

  void CreateDepthStencil() {
    D3D12_DESCRIPTOR_HEAP_DESC heapDescription{};
    heapDescription.NumDescriptors = 1;
    heapDescription.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    heapDescription.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    CheckHR(m_device->CreateDescriptorHeap(&heapDescription,
                                           IID_PPV_ARGS(&m_dsvHeap)),
            "CreateDescriptorHeap(DSV)");

    D3D12_HEAP_PROPERTIES heapProperties{};
    heapProperties.Type = D3D12_HEAP_TYPE_DEFAULT;
    heapProperties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProperties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProperties.CreationNodeMask = 1;
    heapProperties.VisibleNodeMask = 1;

    D3D12_RESOURCE_DESC depthDescription{};
    depthDescription.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depthDescription.Width = m_width;
    depthDescription.Height = m_height;
    depthDescription.DepthOrArraySize = 1;
    depthDescription.MipLevels = 1;
    depthDescription.Format = DXGI_FORMAT_D32_FLOAT;
    depthDescription.SampleDesc.Count = 1;
    depthDescription.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    depthDescription.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearValue{};
    clearValue.Format = DXGI_FORMAT_D32_FLOAT;
    clearValue.DepthStencil.Depth = 1.0f;
    clearValue.DepthStencil.Stencil = 0;

    CheckHR(m_device->CreateCommittedResource(
                &heapProperties, D3D12_HEAP_FLAG_NONE, &depthDescription,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue,
                IID_PPV_ARGS(&m_depthStencil)),
            "CreateCommittedResource(DepthStencil)");

    m_dsvHandle = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
    m_device->CreateDepthStencilView(m_depthStencil.Get(), nullptr,
                                     m_dsvHandle);
  }

  void CreateCommandObjects() {
    CheckHR(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                             IID_PPV_ARGS(&m_commandAllocator)),
            "CreateCommandAllocator");

    CheckHR(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                        m_commandAllocator.Get(), nullptr,
                                        IID_PPV_ARGS(&m_commandList)),
            "CreateCommandList");

    CheckHR(m_commandList->Close(), "Initial CommandList::Close");
  }

  void CreateSynchronizationObjects() {
    CheckHR(
        m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)),
        "CreateFence");

    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_fenceEvent)
      CheckHR(HRESULT_FROM_WIN32(GetLastError()), "CreateEventW");
  }

  void CreateRootSignature() {
    D3D12_ROOT_PARAMETER rootParameter{};
    rootParameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParameter.Descriptor.ShaderRegister = 0;
    rootParameter.Descriptor.RegisterSpace = 0;
    rootParameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rootDescription{};
    rootDescription.NumParameters = 1;
    rootDescription.pParameters = &rootParameter;
    rootDescription.NumStaticSamplers = 0;
    rootDescription.pStaticSamplers = nullptr;
    rootDescription.Flags =
        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> serializedSignature;
    ComPtr<ID3DBlob> errorBlob;

    const HRESULT serializeResult = D3D12SerializeRootSignature(
        &rootDescription, D3D_ROOT_SIGNATURE_VERSION_1, &serializedSignature,
        &errorBlob);

    if (FAILED(serializeResult)) {
      std::string details;
      if (errorBlob) {
        details.assign(static_cast<const char*>(errorBlob->GetBufferPointer()),
                       errorBlob->GetBufferSize());
      }
      throw std::runtime_error("D3D12SerializeRootSignature failed: " +
                               details);
    }

    CheckHR(m_device->CreateRootSignature(
                0, serializedSignature->GetBufferPointer(),
                serializedSignature->GetBufferSize(),
                IID_PPV_ARGS(&m_rootSignature)),
            "CreateRootSignature");
  }

  ComPtr<ID3DBlob> CompileShader(const char* entryPoint, const char* target) {
    UINT compileFlags = D3DCOMPILE_ENABLE_STRICTNESS;

#if defined(_DEBUG)
    compileFlags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif

    ComPtr<ID3DBlob> shaderBlob;
    ComPtr<ID3DBlob> errorBlob;

    const HRESULT result =
        D3DCompile(PhongShaderSource, sizeof(PhongShaderSource) - 1,
                   "PhongShader.hlsl", nullptr, nullptr, entryPoint, target,
                   compileFlags, 0, &shaderBlob, &errorBlob);

    if (FAILED(result)) {
      std::ostringstream message;
      message << "Shader compilation failed for " << entryPoint << ".";

      if (errorBlob) {
        message << "\n";
        message.write(static_cast<const char*>(errorBlob->GetBufferPointer()),
                      static_cast<std::streamsize>(errorBlob->GetBufferSize()));
      }

      throw std::runtime_error(message.str());
    }

    return shaderBlob;
  }

  void CreatePipelineState() {
    const ComPtr<ID3DBlob> vertexShader = CompileShader("VSMain", "vs_5_0");
    const ComPtr<ID3DBlob> pixelShader = CompileShader("PSMain", "ps_5_0");

    const D3D12_INPUT_ELEMENT_DESC inputElements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
         static_cast<UINT>(offsetof(Vertex, Position)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
         static_cast<UINT>(offsetof(Vertex, Normal)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};

    D3D12_BLEND_DESC blendDescription{};
    blendDescription.AlphaToCoverageEnable = FALSE;
    blendDescription.IndependentBlendEnable = FALSE;
    auto& renderTargetBlend = blendDescription.RenderTarget[0];
    renderTargetBlend.BlendEnable = FALSE;
    renderTargetBlend.LogicOpEnable = FALSE;
    renderTargetBlend.SrcBlend = D3D12_BLEND_ONE;
    renderTargetBlend.DestBlend = D3D12_BLEND_ZERO;
    renderTargetBlend.BlendOp = D3D12_BLEND_OP_ADD;
    renderTargetBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
    renderTargetBlend.DestBlendAlpha = D3D12_BLEND_ZERO;
    renderTargetBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    renderTargetBlend.LogicOp = D3D12_LOGIC_OP_NOOP;
    renderTargetBlend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    D3D12_RASTERIZER_DESC rasterizerDescription{};
    rasterizerDescription.FillMode = D3D12_FILL_MODE_SOLID;
    rasterizerDescription.CullMode = D3D12_CULL_MODE_NONE;
    rasterizerDescription.FrontCounterClockwise = FALSE;
    rasterizerDescription.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
    rasterizerDescription.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
    rasterizerDescription.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
    rasterizerDescription.DepthClipEnable = TRUE;
    rasterizerDescription.MultisampleEnable = FALSE;
    rasterizerDescription.AntialiasedLineEnable = FALSE;
    rasterizerDescription.ForcedSampleCount = 0;
    rasterizerDescription.ConservativeRaster =
        D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

    D3D12_DEPTH_STENCIL_DESC depthStencilDescription{};
    depthStencilDescription.DepthEnable = TRUE;
    depthStencilDescription.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    depthStencilDescription.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    depthStencilDescription.StencilEnable = FALSE;
    depthStencilDescription.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
    depthStencilDescription.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
    depthStencilDescription.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
    depthStencilDescription.FrontFace.StencilDepthFailOp =
        D3D12_STENCIL_OP_KEEP;
    depthStencilDescription.FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
    depthStencilDescription.FrontFace.StencilFunc =
        D3D12_COMPARISON_FUNC_ALWAYS;
    depthStencilDescription.BackFace = depthStencilDescription.FrontFace;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDescription{};
    pipelineDescription.pRootSignature = m_rootSignature.Get();
    pipelineDescription.VS = {vertexShader->GetBufferPointer(),
                              vertexShader->GetBufferSize()};
    pipelineDescription.PS = {pixelShader->GetBufferPointer(),
                              pixelShader->GetBufferSize()};
    pipelineDescription.BlendState = blendDescription;
    pipelineDescription.SampleMask = std::numeric_limits<UINT>::max();
    pipelineDescription.RasterizerState = rasterizerDescription;
    pipelineDescription.DepthStencilState = depthStencilDescription;
    pipelineDescription.InputLayout = {
        inputElements, static_cast<UINT>(std::size(inputElements))};
    pipelineDescription.PrimitiveTopologyType =
        D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipelineDescription.NumRenderTargets = 1;
    pipelineDescription.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pipelineDescription.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pipelineDescription.SampleDesc.Count = 1;

    CheckHR(m_device->CreateGraphicsPipelineState(
                &pipelineDescription, IID_PPV_ARGS(&m_pipelineState)),
            "CreateGraphicsPipelineState");
  }

   void CreateGeometry() {
    ObjMesh mesh = ObjLoader::Load(L"african_head.obj");

    if (mesh.Vertices.empty() || mesh.Indices.empty())
      throw std::runtime_error("The OBJ loader returned an empty mesh.");

    const UINT64 vertexBufferSize =
        static_cast<UINT64>(mesh.Vertices.size()) * sizeof(Vertex);
    const UINT64 indexBufferSize =
        static_cast<UINT64>(mesh.Indices.size()) * sizeof(std::uint32_t);

    if (vertexBufferSize > std::numeric_limits<UINT>::max() ||
        indexBufferSize > std::numeric_limits<UINT>::max()) {
      throw std::runtime_error(
          "The OBJ model is too large for a single D3D12 buffer view.");
    }

    if (mesh.Indices.size() > std::numeric_limits<UINT>::max())
      throw std::runtime_error("The OBJ model contains too many indices.");

    m_indexCount = static_cast<UINT>(mesh.Indices.size());

    CreateUploadBuffer(mesh.Vertices.data(), vertexBufferSize, m_vertexBuffer);
    CreateUploadBuffer(mesh.Indices.data(), indexBufferSize, m_indexBuffer);

    m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
    m_vertexBufferView.StrideInBytes = sizeof(Vertex);
    m_vertexBufferView.SizeInBytes = static_cast<UINT>(vertexBufferSize);

    m_indexBufferView.BufferLocation = m_indexBuffer->GetGPUVirtualAddress();
    m_indexBufferView.Format = DXGI_FORMAT_R32_UINT;
    m_indexBufferView.SizeInBytes = static_cast<UINT>(indexBufferSize);
  }

  void CreateCube() {
    const std::array<Vertex, 24> vertices = {
        {{{-1.0f, -1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}},
         {{-1.0f, 1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}},
         {{1.0f, 1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}},
         {{1.0f, -1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}},

         {{1.0f, -1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}},
         {{1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}},
         {{-1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}},
         {{-1.0f, -1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}},

         {{-1.0f, -1.0f, 1.0f}, {-1.0f, 0.0f, 0.0f}},
         {{-1.0f, 1.0f, 1.0f}, {-1.0f, 0.0f, 0.0f}},
         {{-1.0f, 1.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}},
         {{-1.0f, -1.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}},

         {{1.0f, -1.0f, -1.0f}, {1.0f, 0.0f, 0.0f}},
         {{1.0f, 1.0f, -1.0f}, {1.0f, 0.0f, 0.0f}},
         {{1.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 0.0f}},
         {{1.0f, -1.0f, 1.0f}, {1.0f, 0.0f, 0.0f}},

         {{-1.0f, 1.0f, -1.0f}, {0.0f, 1.0f, 0.0f}},
         {{-1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
         {{1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
         {{1.0f, 1.0f, -1.0f}, {0.0f, 1.0f, 0.0f}},

         {{-1.0f, -1.0f, 1.0f}, {0.0f, -1.0f, 0.0f}},
         {{-1.0f, -1.0f, -1.0f}, {0.0f, -1.0f, 0.0f}},
         {{1.0f, -1.0f, -1.0f}, {0.0f, -1.0f, 0.0f}},
         {{1.0f, -1.0f, 1.0f}, {0.0f, -1.0f, 0.0f}}}};

    constexpr std::array<std::uint16_t, IndexCount> indices = {
        {0,  1,  2,  0,  2,  3,  4,  5,  6,  4,  6,  7,
         8,  9,  10, 8,  10, 11, 12, 13, 14, 12, 14, 15,
         16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23}};

    CreateUploadBuffer(vertices.data(), sizeof(vertices), m_vertexBuffer);
    CreateUploadBuffer(indices.data(), sizeof(indices), m_indexBuffer);

    m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
    m_vertexBufferView.StrideInBytes = sizeof(Vertex);
    m_vertexBufferView.SizeInBytes = static_cast<UINT>(sizeof(vertices));

    m_indexBufferView.BufferLocation = m_indexBuffer->GetGPUVirtualAddress();
    m_indexBufferView.Format = DXGI_FORMAT_R16_UINT;
    m_indexBufferView.SizeInBytes = static_cast<UINT>(sizeof(indices));
  }

  void CreateUploadBuffer(const void* data, UINT64 size,
                          ComPtr<ID3D12Resource>& buffer) {
    D3D12_HEAP_PROPERTIES heapProperties{};
    heapProperties.Type = D3D12_HEAP_TYPE_UPLOAD;
    heapProperties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProperties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProperties.CreationNodeMask = 1;
    heapProperties.VisibleNodeMask = 1;

    D3D12_RESOURCE_DESC resourceDescription{};
    resourceDescription.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resourceDescription.Width = size;
    resourceDescription.Height = 1;
    resourceDescription.DepthOrArraySize = 1;
    resourceDescription.MipLevels = 1;
    resourceDescription.SampleDesc.Count = 1;
    resourceDescription.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    CheckHR(
        m_device->CreateCommittedResource(
            &heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDescription,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer)),
        "CreateCommittedResource(UploadBuffer)");

    void* mappedData = nullptr;
    D3D12_RANGE readRange{0, 0};
    CheckHR(buffer->Map(0, &readRange, &mappedData), "UploadBuffer::Map");
    std::memcpy(mappedData, data, static_cast<std::size_t>(size));
    buffer->Unmap(0, nullptr);
  }

  void CreateConstantBuffer() {
    constexpr UINT64 constantBufferSize =
        (sizeof(SceneConstants) + ConstantBufferAlignment - 1) &
        ~(static_cast<UINT64>(ConstantBufferAlignment) - 1);

    D3D12_HEAP_PROPERTIES heapProperties{};
    heapProperties.Type = D3D12_HEAP_TYPE_UPLOAD;
    heapProperties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProperties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProperties.CreationNodeMask = 1;
    heapProperties.VisibleNodeMask = 1;

    D3D12_RESOURCE_DESC resourceDescription{};
    resourceDescription.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resourceDescription.Width = constantBufferSize;
    resourceDescription.Height = 1;
    resourceDescription.DepthOrArraySize = 1;
    resourceDescription.MipLevels = 1;
    resourceDescription.SampleDesc.Count = 1;
    resourceDescription.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    CheckHR(m_device->CreateCommittedResource(
                &heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDescription,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                IID_PPV_ARGS(&m_constantBuffer)),
            "CreateCommittedResource(ConstantBuffer)");

    D3D12_RANGE readRange{0, 0};
    void* mappedData = nullptr;
    CheckHR(m_constantBuffer->Map(0, &readRange, &mappedData),
            "ConstantBuffer::Map");
    m_mappedConstants = static_cast<SceneConstants*>(mappedData);
  }

  void UpdateConstantBuffer(double totalTime) {
    const float time = static_cast<float>(totalTime);

    const XMMATRIX world =
        XMMatrixRotationRollPitchYaw(time * 0.32f, time * 0.48f, time * 0.17f);

    const XMVECTOR cameraPosition = XMVectorSet(0.0f, 0.0f, -5.0f, 1.0f);
    const XMVECTOR cameraTarget = XMVectorZero();
    const XMVECTOR cameraUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    const XMMATRIX view =
        XMMatrixLookAtLH(cameraPosition, cameraTarget, cameraUp);
    const XMMATRIX projection = XMMatrixPerspectiveFovLH(
        XMConvertToRadians(45.0f),
        static_cast<float>(m_width) / static_cast<float>(m_height), 0.1f,
        100.0f);

    SceneConstants constants{};
    XMStoreFloat4x4(&constants.WorldViewProjection, world * view * projection);
    XMStoreFloat4x4(&constants.World, world);

    constants.LightDirection = XMFLOAT4(0.4f, -0.7f, 0.5f, 0.0f);
    constants.LightColor = XMFLOAT4(1.0f, 0.92f, 0.80f, 1.0f);
    constants.AmbientColor = XMFLOAT4(0.16f, 0.17f, 0.22f, 1.0f);
    constants.CameraPosition = XMFLOAT4(0.0f, 0.0f, -5.0f, 1.0f);
    constants.MaterialColor = XMFLOAT4(0.86f, 0.38f, 0.16f, 1.0f);

    *m_mappedConstants = constants;
  }

  void CreateViewport(UINT width, UINT height) {
    m_viewport.TopLeftX = 0.0f;
    m_viewport.TopLeftY = 0.0f;
    m_viewport.Width = static_cast<float>(width);
    m_viewport.Height = static_cast<float>(height);
    m_viewport.MinDepth = 0.0f;
    m_viewport.MaxDepth = 1.0f;

    m_scissorRect.left = 0;
    m_scissorRect.top = 0;
    m_scissorRect.right = static_cast<LONG>(width);
    m_scissorRect.bottom = static_cast<LONG>(height);
  }

  ComPtr<ID3D12Device> m_device;
  ComPtr<ID3D12CommandQueue> m_commandQueue;
  ComPtr<IDXGISwapChain3> m_swapChain;

  ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
  ComPtr<ID3D12DescriptorHeap> m_dsvHeap;
  std::array<ComPtr<ID3D12Resource>, FrameCount> m_renderTargets;
  ComPtr<ID3D12Resource> m_depthStencil;

  ComPtr<ID3D12CommandAllocator> m_commandAllocator;
  ComPtr<ID3D12GraphicsCommandList> m_commandList;
  ComPtr<ID3D12Fence> m_fence;

  ComPtr<ID3D12RootSignature> m_rootSignature;
  ComPtr<ID3D12PipelineState> m_pipelineState;

  ComPtr<ID3D12Resource> m_vertexBuffer;
  ComPtr<ID3D12Resource> m_indexBuffer;
  ComPtr<ID3D12Resource> m_constantBuffer;
  SceneConstants* m_mappedConstants = nullptr;

  D3D12_VERTEX_BUFFER_VIEW m_vertexBufferView{};
  D3D12_INDEX_BUFFER_VIEW m_indexBufferView{};
  D3D12_CPU_DESCRIPTOR_HANDLE m_dsvHandle{};
  D3D12_VIEWPORT m_viewport{};
  D3D12_RECT m_scissorRect{};

  HANDLE m_fenceEvent = nullptr;
  UINT m_rtvDescriptorSize = 0;
  UINT m_frameIndex = 0;
  UINT m_indexCount = 0;
  UINT64 m_fenceValue = 1;
  UINT m_width = 0;
  UINT m_height = 0;
};
