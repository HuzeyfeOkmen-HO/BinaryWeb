// bw_vk — Vulkan renderer via ash 0.38 (safe). Device + image + staging upload.
use ash::vk;

pub struct VkRenderer {
    _entry: ash::Entry,
    instance: Option<ash::Instance>,
    device: Option<ash::Device>,
    physical: vk::PhysicalDevice,
    queue: vk::Queue,
    image: Option<vk::Image>,
    image_mem: Option<vk::DeviceMemory>,
    buf: Option<vk::Buffer>,
    buf_mem: Option<vk::DeviceMemory>,
    pool: Option<vk::CommandPool>,
    cmd: Option<vk::CommandBuffer>,
    surface: Option<vk::SurfaceKHR>,
    swapchain: Option<vk::SwapchainKHR>,
    swapchain_imgs: Vec<vk::Image>,
    swapchain_views: Vec<vk::ImageView>,
    render_pass: Option<vk::RenderPass>,
    image_view: Option<vk::ImageView>,
    sw: u32,
    sh: u32,
    swapchain_dev: Option<ash::khr::swapchain::Device>,
}

impl VkRenderer {
    pub fn new() -> Self {
        let entry = unsafe { ash::Entry::load().expect("ash load") };
        VkRenderer {
            _entry: entry, instance: None, device: None,
            physical: vk::PhysicalDevice::null(), queue: vk::Queue::null(),
            image: None, image_mem: None, buf: None, buf_mem: None, pool: None, cmd: None, sw: 0, sh: 0, swapchain_dev: None, surface: None, swapchain: None, swapchain_imgs: Vec::new(), swapchain_views: Vec::new(), render_pass: None, image_view: None,
        }
    }

    fn inst(&self) -> &ash::Instance { self.instance.as_ref().unwrap() }
    fn dev(&self) -> &ash::Device { self.device.as_ref().unwrap() }

    pub fn init(&mut self) -> Result<(), String> {
        unsafe {
            let app = vk::ApplicationInfo::default()
                .application_name(std::ffi::CStr::from_bytes_with_nul(b"BinaryWeb\0").unwrap())
                .application_version(1)
                .engine_name(std::ffi::CStr::from_bytes_with_nul(b"bw_vk\0").unwrap())
                .engine_version(1)
                .api_version(vk::make_api_version(0, 1, 0, 0));
            let ci = vk::InstanceCreateInfo::default().application_info(&app);
            let instance = self._entry.create_instance(&ci, None).map_err(|e| format!("instance: {e}"))?;
            let devs = instance.enumerate_physical_devices().map_err(|e| format!("devices: {e}"))?;
            let physical = *devs.first().ok_or("no gpu")?;
            let prio = [1.0f32];
            let qci = vk::DeviceQueueCreateInfo::default().queue_family_index(0).queue_priorities(&prio);
            let dci = vk::DeviceCreateInfo::default().queue_create_infos(std::slice::from_ref(&qci));
            let device = instance.create_device(physical, &dci, None).map_err(|e| format!("device: {e}"))?;
            let queue = device.get_device_queue(0, 0);
            self.instance = Some(instance);
            self.physical = physical;
            self.device = Some(device);
            self.queue = queue;
        }
        Ok(())
    }

    fn find_mem_type(&self, type_bits: u32, props: vk::MemoryPropertyFlags) -> Option<u32> {
        let mem = unsafe { self.inst().get_physical_device_memory_properties(self.physical) };
        (0..mem.memory_type_count).find(|&i| {
            (type_bits & (1 << i)) != 0 && mem.memory_types[i as usize].property_flags.contains(props)
        })
    }

    pub fn setup_image(&mut self, w: u32, h: u32) -> Result<(), String> {
        unsafe {
            let ici = vk::ImageCreateInfo::default()
                .image_type(vk::ImageType::TYPE_2D)
                .format(vk::Format::R8G8B8A8_UNORM)
                .extent(vk::Extent3D { width: w, height: h, depth: 1 })
                .mip_levels(1).array_layers(1)
                .samples(vk::SampleCountFlags::TYPE_1)
                .tiling(vk::ImageTiling::OPTIMAL)
                .usage(vk::ImageUsageFlags::TRANSFER_DST | vk::ImageUsageFlags::SAMPLED)
                .sharing_mode(vk::SharingMode::EXCLUSIVE)
                .initial_layout(vk::ImageLayout::UNDEFINED);
            let image = self.dev().create_image(&ici, None).map_err(|e| format!("image: {e}"))?;
            let req = self.dev().get_image_memory_requirements(image);
            let mtype = self.find_mem_type(req.memory_type_bits, vk::MemoryPropertyFlags::DEVICE_LOCAL).ok_or("no img mem type")?;
            let ai = vk::MemoryAllocateInfo::default().allocation_size(req.size).memory_type_index(mtype);
            let image_mem = self.dev().allocate_memory(&ai, None).map_err(|e| format!("img mem: {e}"))?;
            self.dev().bind_image_memory(image, image_mem, 0).map_err(|e| format!("bind img: {e}"))?;
            self.image = Some(image);
            self.image_mem = Some(image_mem);

            let bci = vk::BufferCreateInfo::default()
                .size((w * 4 * h) as u64)
                .usage(vk::BufferUsageFlags::TRANSFER_SRC)
                .sharing_mode(vk::SharingMode::EXCLUSIVE);
            let buf = self.dev().create_buffer(&bci, None).map_err(|e| format!("buf: {e}"))?;
            let breq = self.dev().get_buffer_memory_requirements(buf);
            let btype = self.find_mem_type(breq.memory_type_bits,
                vk::MemoryPropertyFlags::HOST_VISIBLE | vk::MemoryPropertyFlags::HOST_COHERENT).ok_or("no buf mem type")?;
            let bai = vk::MemoryAllocateInfo::default().allocation_size(breq.size).memory_type_index(btype);
            let buf_mem = self.dev().allocate_memory(&bai, None).map_err(|e| format!("buf mem: {e}"))?;
            self.dev().bind_buffer_memory(buf, buf_mem, 0).map_err(|e| format!("bind buf: {e}"))?;
            self.buf = Some(buf);
            self.buf_mem = Some(buf_mem);

            let cpi = vk::CommandPoolCreateInfo::default().queue_family_index(0);
            let pool = self.dev().create_command_pool(&cpi, None).map_err(|e| format!("pool: {e}"))?;
            let cbai = vk::CommandBufferAllocateInfo::default()
                .command_pool(pool).level(vk::CommandBufferLevel::PRIMARY).command_buffer_count(1);
            let cmds = self.dev().allocate_command_buffers(&cbai).map_err(|e| format!("cmds: {e}"))?;
            self.pool = Some(pool);
            self.cmd = Some(cmds[0]);
        }
        Ok(())
    }

    pub fn upload_rgb(&mut self, rgb: &[u8], w: u32, h: u32) -> Result<(), String> {
        unsafe {
            let buf = self.buf.ok_or("no buf")?;
            let buf_mem = self.buf_mem.ok_or("no buf mem")?;
            let image = self.image.ok_or("no image")?;
            let cmd = self.cmd.ok_or("no cmd")?;
            let ptr = self.dev().map_memory(buf_mem, 0, (w * 4 * h) as u64, vk::MemoryMapFlags::empty())
                .map_err(|e| format!("map: {e}"))?;
            let dst = ptr as *mut u8;
            for y in 0..h as usize {
                for x in 0..w as usize {
                    let si = (y * w as usize + x) * 3;
                    let di = (y * w as usize + x) * 4;
                    *dst.add(di) = *rgb.get(si).unwrap_or(&0);
                    *dst.add(di + 1) = *rgb.get(si + 1).unwrap_or(&0);
                    *dst.add(di + 2) = *rgb.get(si + 2).unwrap_or(&0);
                    *dst.add(di + 3) = 255;
                }
            }
            self.dev().unmap_memory(buf_mem);

            let bi = vk::CommandBufferBeginInfo::default()
                .flags(vk::CommandBufferUsageFlags::ONE_TIME_SUBMIT);
            self.dev().begin_command_buffer(cmd, &bi).map_err(|e| format!("begin: {e}"))?;
            let copy = vk::BufferImageCopy::default()
                .buffer_row_length(w)
                .image_extent(vk::Extent3D { width: w, height: h, depth: 1 });
            self.dev().cmd_copy_buffer_to_image(cmd, buf, image,
                vk::ImageLayout::TRANSFER_DST_OPTIMAL, std::slice::from_ref(&copy));
            self.dev().end_command_buffer(cmd).map_err(|e| format!("end: {e}"))?;
            let si = vk::SubmitInfo::default().command_buffers(std::slice::from_ref(&cmd));
            self.dev().queue_submit(self.queue, std::slice::from_ref(&si), vk::Fence::null())
                .map_err(|e| format!("submit: {e}"))?;
            self.dev().queue_wait_idle(self.queue).map_err(|e| format!("wait: {e}"))?;
        }
        Ok(())
    }

    /// Create swapchain from an external VkSurfaceKHR (from SDL).
    pub fn setup_swapchain(&mut self, surface: vk::SurfaceKHR, w: u32, h: u32) -> Result<(), String> {
        unsafe {
            self.surface = Some(surface);
            self.sw = w; self.sh = h;
            let scd = ash::khr::swapchain::Device::new(self.inst(), self.dev());
            self.swapchain_dev = Some(scd);
            let sci = vk::SwapchainCreateInfoKHR::default()
                .surface(surface)
                .min_image_count(2)
                .image_format(vk::Format::R8G8B8A8_UNORM)
                .image_extent(vk::Extent2D { width: w, height: h })
                .image_array_layers(1)
                .image_usage(vk::ImageUsageFlags::TRANSFER_DST)
                .image_sharing_mode(vk::SharingMode::EXCLUSIVE)
                .pre_transform(vk::SurfaceTransformFlagsKHR::IDENTITY)
                .composite_alpha(vk::CompositeAlphaFlagsKHR::OPAQUE)
                .present_mode(vk::PresentModeKHR::FIFO)
                .clipped(true);
            let sc = self.swapchain_dev.as_ref().unwrap().create_swapchain(&sci, None).map_err(|e| format!("swapchain: {e}"))?;
            let imgs = self.swapchain_dev.as_ref().unwrap().get_swapchain_images(sc).map_err(|e| format!("sc imgs: {e}"))?;
            self.swapchain = Some(sc);
            self.swapchain_imgs = imgs;
        }
        Ok(())
    }

    /// Blit the uploaded image to the current swapchain image and present.
    pub fn present(&mut self) -> Result<(), String> {
        unsafe {
            let dev = self.dev();
            let sc = self.swapchain.ok_or("no swapchain")?;
            let img = self.image.ok_or("no image")?;
            let idx = self.swapchain_dev.as_ref().unwrap().acquire_next_image(sc, u64::MAX, vk::Semaphore::null(), vk::Fence::null())
                .map_err(|e| format!("acquire: {e}"))?.0;
            let dst = *self.swapchain_imgs.get(idx as usize).ok_or("bad idx")?;
            let cmd = self.cmd.ok_or("no cmd")?;
            let bi = vk::CommandBufferBeginInfo::default().flags(vk::CommandBufferUsageFlags::ONE_TIME_SUBMIT);
            dev.begin_command_buffer(cmd, &bi).map_err(|e| format!("begin: {e}"))?;
            let copy = vk::ImageCopy::default()
                .src_subresource(vk::ImageSubresourceLayers::default().aspect_mask(vk::ImageAspectFlags::COLOR).layer_count(1))
                .dst_subresource(vk::ImageSubresourceLayers::default().aspect_mask(vk::ImageAspectFlags::COLOR).layer_count(1))
                .src_offset(vk::Offset3D::default())
                .dst_offset(vk::Offset3D::default())
                .extent(vk::Extent3D { width: self.sw, height: self.sh, depth: 1 });
            dev.cmd_copy_image(cmd, img, vk::ImageLayout::TRANSFER_SRC_OPTIMAL, dst,
                vk::ImageLayout::TRANSFER_DST_OPTIMAL, std::slice::from_ref(&copy));
            dev.end_command_buffer(cmd).map_err(|e| format!("end: {e}"))?;
            let si = vk::SubmitInfo::default().command_buffers(std::slice::from_ref(&cmd));
            dev.queue_submit(self.queue, std::slice::from_ref(&si), vk::Fence::null()).map_err(|e| format!("submit: {e}"))?;
            dev.queue_wait_idle(self.queue).ok();
            let pi = vk::PresentInfoKHR::default().swapchains(std::slice::from_ref(&sc)).image_indices(std::slice::from_ref(&idx));
            self.swapchain_dev.as_ref().unwrap().queue_present(self.queue, &pi).map_err(|e| format!("present: {e}"))?;
        }
        Ok(())
    }

    pub fn close(&mut self) {
        unsafe {
            let dev = self.device.take();
            let inst = self.instance.take();
            if let Some(d) = dev {
                if let (Some(img), Some(imem)) = (self.image, self.image_mem) {
                    d.destroy_image(img, None); d.free_memory(imem, None);
                }
                if let (Some(buf), Some(bmem)) = (self.buf, self.buf_mem) {
                    d.destroy_buffer(buf, None); d.free_memory(bmem, None);
                }
                if let Some(pool) = self.pool { d.destroy_command_pool(pool, None); }
                d.destroy_device(None);
            }
            if let Some(i) = inst { i.destroy_instance(None); }
        }
    }
}

impl Drop for VkRenderer { fn drop(&mut self) { self.close(); } }